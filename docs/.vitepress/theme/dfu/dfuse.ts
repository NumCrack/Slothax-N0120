/**
 * Minimal WebUSB implementation of USB DFU 1.1 with the ST "DfuSe" extensions
 *
 * DfuSe flow per flash operation:
 *   1. Abort to dfuIDLE.
 *   2. For every sector overlapping [address, address + size): ERASE (0x41 + addr).
 *   3. For every chunk of wTransferSize bytes: SET_ADDRESS (0x21 + addr), then
 *      DFU_DNLOAD with wBlockNum = 2 carrying the chunk.
 *   4. Abort back to dfuIDLE.
 */

export const DFU_USB_FILTERS: USBDeviceFilter[] = [
  { vendorId: 0x0483, productId: 0xa291 }
]

const DFU_REQUEST = {
  DETACH: 0x00,
  DNLOAD: 0x01,
  UPLOAD: 0x02,
  GETSTATUS: 0x03,
  CLRSTATUS: 0x04,
  GETSTATE: 0x05,
  ABORT: 0x06,
} as const

export const DFU_STATE = {
  appIDLE: 0,
  appDETACH: 1,
  dfuIDLE: 2,
  dfuDNLOAD_SYNC: 3,
  dfuDNBUSY: 4,
  dfuDNLOAD_IDLE: 5,
  dfuMANIFEST_SYNC: 6,
  dfuMANIFEST: 7,
  dfuMANIFEST_WAIT_RESET: 8,
  dfuUPLOAD_IDLE: 9,
  dfuERROR: 10,
} as const

const STATE_NAMES = Object.fromEntries(Object.entries(DFU_STATE).map(([k, v]) => [v, k]))

const DFU_STATUS_OK = 0x00

const DFUSE_COMMAND = {
  SET_ADDRESS: 0x21,
  ERASE: 0x41,
} as const

const DEFAULT_TRANSFER_SIZE = 2048

export interface MemorySegment {
  start: number
  end: number
  sectorSize: number
  readable: boolean
  erasable: boolean
  writable: boolean
}

export interface MemoryLayout {
  name: string
  segments: MemorySegment[]
}

export interface DfuInterface {
  configurationValue: number
  interfaceNumber: number
  alternateSetting: number
  name: string
  memory: MemoryLayout | null
  transferSize: number
  manifestationTolerant: boolean
}

export interface DfuStatus {
  status: number
  pollTimeout: number
  state: number
}

export type ProgressPhase = 'erase' | 'write' | 'verify'
export type ProgressCallback = (phase: ProgressPhase, done: number, total: number) => void
export type LogCallback = (message: string) => void

const sleep = (ms: number) => new Promise<void>((r) => setTimeout(r, ms))

export const hex = (n: number) => '0x' + (n >>> 0).toString(16).padStart(8, '0')

/**
 * Parse a DfuSe memory descriptor string, e.g.
 *   "@External Flash /0x90000000/1024*004Kg"
 *   "@Internal Flash /0x08000000/04*016Kg,01*064Kg,07*128Kg"
 * Format: @name/addr/count*size[unit]flags,count*size[unit]flags/addr/...
 */
export function parseMemoryLayout(descriptor: string): MemoryLayout | null {
  if (!descriptor || !descriptor.startsWith('@')) return null
  const parts = descriptor.slice(1).split('/')
  const name = parts[0].trim()
  const segments: MemorySegment[] = []

  for (let i = 1; i + 1 < parts.length; i += 2) {
    let address = parseInt(parts[i].trim(), 16)
    if (Number.isNaN(address)) return null
    for (const spec of parts[i + 1].split(',')) {
      const m = spec.match(/^\s*(\d+)\s*\*\s*(\d+)\s*([BKM ]?)\s*([a-g])/i)
      if (!m) return null
      const count = parseInt(m[1], 10)
      let size = parseInt(m[2], 10)
      const unit = m[3].toUpperCase()
      if (unit === 'K') size *= 1024
      else if (unit === 'M') size *= 1024 * 1024
      const flags = m[4].toLowerCase().charCodeAt(0) - 'a'.charCodeAt(0) + 1
      segments.push({
        start: address,
        end: address + count * size,
        sectorSize: size,
        readable: (flags & 1) !== 0,
        erasable: (flags & 2) !== 0,
        writable: (flags & 4) !== 0,
      })
      address += count * size
    }
  }
  return segments.length ? { name, segments } : null
}

async function getDescriptor(device: USBDevice, type: number, index: number, length: number, langId = 0) {
  const result = await device.controlTransferIn(
    { requestType: 'standard', recipient: 'device', request: 0x06, value: (type << 8) | index, index: langId },
    length,
  )
  if (result.status !== 'ok' || !result.data) throw new Error(`GET_DESCRIPTOR(${type}, ${index}) failed: ${result.status}`)
  return new Uint8Array(result.data.buffer, result.data.byteOffset, result.data.byteLength)
}

async function readStringDescriptor(device: USBDevice, index: number): Promise<string> {
  if (!index) return ''
  const langs = await getDescriptor(device, 0x03, 0, 255)
  const langId = langs.length >= 4 ? langs[2] | (langs[3] << 8) : 0x0409
  const d = await getDescriptor(device, 0x03, index, 255, langId)
  const len = Math.min(d[0], d.length)
  return new TextDecoder('utf-16le').decode(d.subarray(2, len))
}

export async function listDfuInterfaces(device: USBDevice): Promise<DfuInterface[]> {
  const configIndex = 0
  const head = await getDescriptor(device, 0x02, configIndex, 9)
  const totalLength = head[2] | (head[3] << 8)
  const bytes = await getDescriptor(device, 0x02, configIndex, totalLength)
  const configurationValue = bytes[5]

  const found: { interfaceNumber: number; alternateSetting: number; iInterface: number }[] = []
  let transferSize = DEFAULT_TRANSFER_SIZE
  let manifestationTolerant = false

  for (let i = 0; i + 1 < bytes.length; ) {
    const len = bytes[i]
    const type = bytes[i + 1]
    if (len < 2) break
    if (type === 0x04 && len >= 9) {
      const cls = bytes[i + 5]
      const sub = bytes[i + 6]
      if (cls === 0xfe && sub === 0x01) {
        found.push({ interfaceNumber: bytes[i + 2], alternateSetting: bytes[i + 3], iInterface: bytes[i + 8] })
      }
    } else if (type === 0x21 && len >= 7) {
      manifestationTolerant = (bytes[i + 2] & 0x04) !== 0
      transferSize = bytes[i + 5] | (bytes[i + 6] << 8) || DEFAULT_TRANSFER_SIZE
    }
    i += len
  }

  const config = device.configurations.find((c) => c.configurationValue === configurationValue)
  const result: DfuInterface[] = []
  for (const f of found) {
    let name =
      config?.interfaces
        .find((it) => it.interfaceNumber === f.interfaceNumber)
        ?.alternates.find((a) => a.alternateSetting === f.alternateSetting)?.interfaceName ?? ''
    if (!name) {
      try {
        name = await readStringDescriptor(device, f.iInterface)
      } catch {
        name = ''
      }
    }
    result.push({
      configurationValue,
      interfaceNumber: f.interfaceNumber,
      alternateSetting: f.alternateSetting,
      name,
      memory: parseMemoryLayout(name),
      transferSize,
      manifestationTolerant,
    })
  }
  return result
}

export class DfuSeDevice {
  log: LogCallback = () => {}

  constructor(
    readonly device: USBDevice,
    readonly iface: DfuInterface,
  ) {}

  async open() {
    if (!this.device.opened) await this.device.open()
    if (this.device.configuration?.configurationValue !== this.iface.configurationValue) {
      await this.device.selectConfiguration(this.iface.configurationValue)
    }
    await this.device.claimInterface(this.iface.interfaceNumber)
    await this.device.selectAlternateInterface(this.iface.interfaceNumber, this.iface.alternateSetting)
  }

  async close() {
    try {
      await this.device.releaseInterface(this.iface.interfaceNumber)
    } catch { }
    try {
      await this.device.close()
    } catch { }
  }

  private async requestOut(request: number, value: number, data?: BufferSource) {
    const r = await this.device.controlTransferOut(
      { requestType: 'class', recipient: 'interface', request, value, index: this.iface.interfaceNumber },
      data,
    )
    if (r.status !== 'ok') throw new Error(`DFU request 0x${request.toString(16)} failed: ${r.status}`)
    return r.bytesWritten
  }

  private async requestIn(request: number, value: number, length: number) {
    const r = await this.device.controlTransferIn(
      { requestType: 'class', recipient: 'interface', request, value, index: this.iface.interfaceNumber },
      length,
    )
    if (r.status !== 'ok' || !r.data) throw new Error(`DFU request 0x${request.toString(16)} failed: ${r.status}`)
    return r.data
  }

  async getStatus(): Promise<DfuStatus> {
    const d = await this.requestIn(DFU_REQUEST.GETSTATUS, 0, 6)
    return {
      status: d.getUint8(0),
      pollTimeout: d.getUint8(1) | (d.getUint8(2) << 8) | (d.getUint8(3) << 16),
      state: d.getUint8(4),
    }
  }

  clearStatus() {
    return this.requestOut(DFU_REQUEST.CLRSTATUS, 0)
  }

  abort() {
    return this.requestOut(DFU_REQUEST.ABORT, 0)
  }

  dnload(blockNum: number, data: Uint8Array<ArrayBuffer>) {
    return this.requestOut(DFU_REQUEST.DNLOAD, blockNum, data)
  }

  async upload(blockNum: number, length: number) {
    const d = await this.requestIn(DFU_REQUEST.UPLOAD, blockNum, length)
    return new Uint8Array(d.buffer, d.byteOffset, d.byteLength)
  }

  async abortToIdle() {
    let s = await this.getStatus()
    if (s.state === DFU_STATE.dfuERROR) {
      await this.clearStatus()
      s = await this.getStatus()
    }
    if (s.state !== DFU_STATE.dfuIDLE) {
      await this.abort()
      s = await this.getStatus()
      if (s.state === DFU_STATE.dfuERROR) {
        await this.clearStatus()
        s = await this.getStatus()
      }
    }
    if (s.state !== DFU_STATE.dfuIDLE) {
      throw new Error(`Could not reach dfuIDLE (state: ${STATE_NAMES[s.state] ?? s.state})`)
    }
  }

  private async waitWhileBusy(): Promise<DfuStatus> {
    let failures = 0
    for (;;) {
      let s: DfuStatus
      try {
        s = await this.getStatus()
        failures = 0
      } catch (e) {
        if (++failures > 20) throw e
        await sleep(100)
        continue
      }
      if (s.state !== DFU_STATE.dfuDNBUSY && s.state !== DFU_STATE.dfuMANIFEST) return s
      await sleep(Math.max(s.pollTimeout, 1))
    }
  }

  private async expectDownloadIdle(what: string) {
    const s = await this.waitWhileBusy()
    if (s.status !== DFU_STATUS_OK || s.state !== DFU_STATE.dfuDNLOAD_IDLE) {
      throw new Error(
        `${what} failed (status ${s.status}, state ${STATE_NAMES[s.state] ?? s.state})`,
      )
    }
  }

  private async dfuseCommand(command: number, address: number) {
    const payload = new Uint8Array(5)
    payload[0] = command
    new DataView(payload.buffer).setUint32(1, address >>> 0, true)
    await this.dnload(0, payload)
    const name = command === DFUSE_COMMAND.ERASE ? 'Erase' : 'Set address'
    await this.expectDownloadIdle(`${name} ${hex(address)}`)
  }

  private segmentAt(address: number): MemorySegment | undefined {
    return this.iface.memory?.segments.find((s) => address >= s.start && address < s.end)
  }

  sectorsFor(address: number, size: number): number[] {
    if (!this.iface.memory) throw new Error('Device did not report a DfuSe memory layout')
    const end = address + size
    const sectors: number[] = []
    let cursor = address
    while (cursor < end) {
      const seg = this.segmentAt(cursor)
      if (!seg) throw new Error(`Address ${hex(cursor)} is outside the device memory map`)
      if (!seg.writable) throw new Error(`Address ${hex(cursor)} is not writable`)
      const sectorStart = seg.start + Math.floor((cursor - seg.start) / seg.sectorSize) * seg.sectorSize
      if (seg.erasable) sectors.push(sectorStart)
      cursor = sectorStart + seg.sectorSize
    }
    return sectors
  }

  async write(address: number, data: Uint8Array<ArrayBuffer>, onProgress?: ProgressCallback) {
    const xfer = this.iface.transferSize
    await this.abortToIdle()

    const sectors = this.sectorsFor(address, data.length)
    this.log(`Erasing ${sectors.length} sector(s) from ${hex(address)}…`)
    for (let i = 0; i < sectors.length; i++) {
      onProgress?.('erase', i, sectors.length)
      await this.dfuseCommand(DFUSE_COMMAND.ERASE, sectors[i])
    }
    onProgress?.('erase', sectors.length, sectors.length)

    this.log(`Writing ${data.length} bytes in ${xfer}-byte chunks…`)
    for (let offset = 0; offset < data.length; offset += xfer) {
      onProgress?.('write', offset, data.length)
      const chunk = data.subarray(offset, Math.min(offset + xfer, data.length))
      await this.dfuseCommand(DFUSE_COMMAND.SET_ADDRESS, address + offset)
      await this.dnload(2, chunk)
      await this.expectDownloadIdle(`Write at ${hex(address + offset)}`)
    }
    onProgress?.('write', data.length, data.length)

    await this.abortToIdle()
  }

  async read(address: number, length: number, onProgress?: ProgressCallback): Promise<Uint8Array> {
    const xfer = this.iface.transferSize
    await this.abortToIdle()
    await this.dfuseCommand(DFUSE_COMMAND.SET_ADDRESS, address)
    await this.abortToIdle()

    const out = new Uint8Array(length)
    let block = 2
    let totalRead = 0
    for (let offset = 0; offset < length; ) {
      onProgress?.('verify', offset, length)
      const want = Math.min(xfer, length - offset)
      const chunk = await this.upload(block++, want)
      const got = Math.min(chunk.length, want)
      out.set(chunk.subarray(0, got), offset)
      offset += got
      totalRead += got
      if (chunk.length < want) break
    }
    onProgress?.('verify', length, length)
    await this.abortToIdle()
    return out.subarray(0, totalRead)
  }

  async leave(address: number) {
    await this.abortToIdle()
    await this.dfuseCommand(DFUSE_COMMAND.SET_ADDRESS, address)
    await this.dnload(2, new Uint8Array(0))
    for (;;) {
      try {
        const s = await this.getStatus()
        if (s.state === DFU_STATE.dfuMANIFEST || s.state === DFU_STATE.dfuERROR) break
        await sleep(Math.max(s.pollTimeout, 50))
      } catch {
        break
      }
    }
  }
}
