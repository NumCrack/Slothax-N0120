<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, reactive, ref, shallowRef } from 'vue'
import { withBase } from 'vitepress'
import * as ed from '@noble/ed25519'
import {
  DFU_USB_FILTERS,
  DfuSeDevice,
  listDfuInterfaces,
  type ProgressPhase,
} from '../dfu/dfuse'
import slotAUrl from '../assets/slot_a.bin?url'
import slotBUrl from '../assets/slot_b.bin?url'

type SlotId = 'A' | 'B'

interface SlotData {
  id: SlotId
  valid: boolean
  cause?: string
  version?: string
  patch?: string
  stackptr?: number
  startptr?: number
  data?: Uint8Array
}

const NUMWORKS_PUBKEY = '48bdfc8bf3a67e1a1795b4de0db30133bdd02138109dcccd193486d27dedcd5e'
const MAX_SUPPORTED_VERSION = [26, 4, 0]
const iconUrl = withBase('/icon.png')
const SLOT_URLS: Record<SlotId, string> = { A: slotAUrl, B: slotBUrl }

const supported = ref(false)
const usbDevice = shallowRef<USBDevice | null>(null)
const dfu = shallowRef<DfuSeDevice | null>(null)
const busy = ref(false)
const statusText = ref('')
const slotInfo = reactive<Partial<Record<SlotId, SlotData>>>({})
const logs = ref<{ text: string; kind: 'info' | 'ok' | 'error' }[]>([])
const progress = reactive({ label: '', done: 0, total: 0 })

const percent = computed(() =>
  progress.total ? Math.round((progress.done / progress.total) * 100) : 0,
)
const deviceLabel = computed(() => {
  const d = usbDevice.value
  if (!d) return ''
  const id = `${d.vendorId.toString(16).padStart(4, '0')}:${d.productId.toString(16).padStart(4, '0')}`
  return `${d.productName || 'DFU device'} (${id})`
})

function log(text: string, kind: 'info' | 'ok' | 'error' = 'info') {
  logs.value.push({ text, kind })
}

function setStatus(text: string, kind: 'info' | 'ok' | 'error' = 'info') {
  statusText.value = text
  log(text, kind)
}

function setProgress(label: string, done: number, total: number) {
  progress.label = label
  progress.done = done
  progress.total = total
}

function slotAddr(slot: SlotId): [number, number] {
  return slot === 'A' ? [0x90000000, 0x903fffff] : [0x90400000, 0x907fffff]
}

function other(slot: SlotId): SlotId {
  return slot === 'A' ? 'B' : 'A'
}

function checkIfBootloader(d: DfuSeDevice): boolean {
  const segments = d.iface.memory?.segments ?? []
  const total = segments.reduce((sum, s) => sum + s.end - s.start, 0)
  return total === 8 * 1024 * 1024
}

function readFString(dv: DataView, index: number, len: number): string {
  let out = ''
  for (let i = 0; i < len; i++) {
    const chr = dv.getUint8(index + i)
    if (chr === 0) break
    out += String.fromCharCode(chr)
  }
  return out
}

async function checkSign(dv: DataView): Promise<boolean> {
  const length = dv.getUint32(0x4, true)
  if (length > 0x00400000) return false
  const data = new Uint8Array(dv.buffer).slice(8, length + 8)
  const signature = new Uint8Array(dv.buffer).slice(length + 8, length + 8 + 64)
  const pubKey = ed.etc.hexToBytes(NUMWORKS_PUBKEY)
  try {
    return await ed.verifyAsync(signature, data, pubKey)
  } catch (e) {
    console.error(e)
    return false
  }
}

async function readSlot(slot: SlotId, d: DfuSeDevice): Promise<SlotData> {
  setStatus(`Reading slot ${slot}…`)
  const [start, end] = slotAddr(slot)
  const size = end - start + 1
  const data = await d.read(start, size, (_phase: ProgressPhase, done: number, total: number) =>
    setProgress(`Reading slot ${slot}`, done, total),
  )
  const dv = new DataView(data.buffer, data.byteOffset, data.byteLength)

  if (!(await checkSign(dv))) {
    return { id: slot, valid: false, cause: 'Signature' }
  }

  const kernel_header = dv.getUint32(0x8, false)
  const kernel_version = readFString(dv, 0x0c, 8)
  const kernel_patch = readFString(dv, 0x14, 8)
  const kernel_footer = dv.getUint32(0x1c, false)
  const kernel_stackptr = dv.getUint32(0x20, true)
  const kernel_startptr = dv.getUint32(0x24, true)

  if (kernel_header !== 0xf00dc0de || kernel_footer !== 0xf00dc0de)
    return { id: slot, valid: false, cause: 'Magic' }

  if (kernel_stackptr < 0x20000000 || kernel_stackptr >= 0x40000000)
    return { id: slot, valid: false, cause: 'StackPtr' }

  if (kernel_startptr < 0x90000000 || kernel_startptr >= 0x90800000)
    return { id: slot, valid: false, cause: 'StartPtr' }

  return {
    id: slot,
    valid: true,
    version: kernel_version,
    patch: kernel_patch,
    stackptr: kernel_stackptr,
    startptr: kernel_startptr,
    data,
  }
}

function parseVersion(version: string): number[] | null {
  const m = /^(\d+)\.(\d+)(?:\.(\d+))?$/.exec(version.trim())
  if (!m) return null
  return [Number(m[1]), Number(m[2]), Number(m[3] ?? 0)]
}

function isVersionSupported(version: string | undefined): boolean {
  const v = version ? parseVersion(version) : null
  if (!v) return false
  for (let i = 0; i < 3; i++) {
    if (v[i] !== MAX_SUPPORTED_VERSION[i]) return v[i] < MAX_SUPPORTED_VERSION[i]
  }
  return true
}

function rejectUnsupportedVersion(slot: SlotData): boolean {
  if (isVersionSupported(slot.version)) return false
  setStatus(
    `Slot ${slot.id} runs Epsilon ${slot.version || '(unknown)'}, which is not supported. ` +
      `Only versions up to ${MAX_SUPPORTED_VERSION.join('.')} can be flashed.`,
    'error',
  )
  return true
}

function checkSetup(slot: SlotData): boolean {
  if (!slot.valid || slot.startptr === undefined) return false
  const [otherStart, otherEnd] = slotAddr(other(slot.id))
  return slot.startptr >= otherStart && slot.startptr <= otherEnd
}

async function fetchFirmware(slot: SlotId): Promise<Uint8Array<ArrayBuffer>> {
  const url = SLOT_URLS[slot]
  const res = await fetch(url)
  if (!res.ok) throw new Error(`Could not download slot ${slot} firmware (HTTP ${res.status})`)
  return new Uint8Array(await res.arrayBuffer()) as Uint8Array<ArrayBuffer>
}

async function flashPayload(slot: SlotId, d: DfuSeDevice) {
  setStatus(`Flashing payload to slot ${slot}…`)
  const data = await fetchFirmware(slot)
  const [address] = slotAddr(slot)
  await d.write(address, data, (phase, done, total) =>
    setProgress(`Slot ${slot} — ${phase === 'erase' ? 'Erasing' : 'Writing'}`, done, total),
  )
  setStatus('Launching firmware…')
  await d.leave(address)
  setStatus('Payload has been flashed and should launch. If not, press reset.', 'ok')
}

async function swapSlot(src: SlotData, d: DfuSeDevice) {
  setStatus(`Copying slot ${src.id} to slot ${other(src.id)}…`)
  if (!src.data) throw new Error('No slot data to copy')
  const [destStart] = slotAddr(other(src.id))
  const copy = new Uint8Array(src.data) as Uint8Array<ArrayBuffer>
  await d.write(destStart, copy, (phase, done, total) =>
    setProgress(
      `Slot ${src.id}→${other(src.id)} — ${phase === 'erase' ? 'Erasing' : 'Writing'}`,
      done,
      total,
    ),
  )
}

async function runSmartFlow(d: DfuSeDevice) {
  if (!checkIfBootloader(d)) {
    setStatus(
      'You are not in recovery mode. Please hold the 6 button and press reset, then reconnect.',
      'error',
    )
    return
  }

  const A = await readSlot('A', d)
  slotInfo.A = A
  if (checkSetup(A)) {
    if (rejectUnsupportedVersion(A)) return
    await flashPayload(other(A.id), d)
    return
  }
  if (A.valid) {
    if (rejectUnsupportedVersion(A)) return
    await swapSlot(A, d)
    await flashPayload('A', d)
    return
  }

  const B = await readSlot('B', d)
  slotInfo.B = B
  if (checkSetup(B)) {
    if (rejectUnsupportedVersion(B)) return
    await flashPayload(other(B.id), d)
    return
  }
  if (B.valid) {
    if (rejectUnsupportedVersion(B)) return
    await swapSlot(B, d)
    await flashPayload('B', d)
    return
  }

  setStatus(
    "Both of your slots are invalid, please follow the recovery procedure on Numworks' website.",
    'error',
  )
}

function onDisconnect(e: USBConnectionEvent) {
  if (e.device === usbDevice.value) {
    log('Device disconnected.')
    usbDevice.value = null
    dfu.value = null
    slotInfo.A = undefined
    slotInfo.B = undefined
  }
}

onMounted(() => {
  supported.value = typeof navigator !== 'undefined' && 'usb' in navigator
  if (supported.value) navigator.usb.addEventListener('disconnect', onDisconnect)
})

onBeforeUnmount(() => {
  if (supported.value) navigator.usb.removeEventListener('disconnect', onDisconnect)
  dfu.value?.close()
})

async function connect() {
  try {
    const device = await navigator.usb.requestDevice({ filters: DFU_USB_FILTERS })
    await device.open()
    if (device.configuration === null) await device.selectConfiguration(1)
    usbDevice.value = device
    const interfaces = await listDfuInterfaces(device)
    if (!interfaces.length) throw new Error('No DFU interface found on this device')
    const iface = interfaces.find((i) => i.alternateSetting === 0) ?? interfaces[0]
    const d = new DfuSeDevice(device, iface)
    d.log = (m) => log(m)
    await d.open()
    dfu.value = d
    log(`Connected: ${deviceLabel.value}`, 'ok')
    busy.value = true
    try {
      await runSmartFlow(d)
    } finally {
      busy.value = false
    }
  } catch (e) {
    if ((e as DOMException)?.name === 'NotFoundError') return
    log(`Error: ${(e as Error).message}`, 'error')
    statusText.value = `Error: ${(e as Error).message}`
    busy.value = false
  }
}

async function disconnect() {
  await dfu.value?.close()
  if (usbDevice.value?.opened) await usbDevice.value.close().catch(() => {})
  dfu.value = null
  usbDevice.value = null
  slotInfo.A = undefined
  slotInfo.B = undefined
  statusText.value = ''
}
</script>

<template>
  <div class="flasher">
    <div v-if="!supported" class="banner">
      <img class="banner-icon" :src="iconUrl" alt="" aria-hidden="true" />
      <div class="banner-body">
        <strong>This tool needs a Chromium browser.</strong>
        <span>Flashing uses WebUSB, which is only available in Chrome, Edge, or Opera over HTTPS or localhost. Firefox and Safari do not support WebUSB.</span>
      </div>
    </div>

    <template v-else>
      <section class="card" :class="{ active: !usbDevice, done: !!usbDevice }">
        <div class="card-head">
          <span class="badge">
            <span v-if="usbDevice" class="check" aria-hidden="true">&#10003;</span>
            <span v-else>1</span>
          </span>
          <h3>Flash LibreCalc Bootloader</h3>
          <span v-if="usbDevice" class="status-pill">Connected</span>
        </div>
        <div class="row">
          <button v-if="!usbDevice" @click="connect">Connect calculator</button>
          <template v-else>
            <span class="device">{{ deviceLabel }}</span>
            <button class="btn-secondary" :disabled="busy" @click="disconnect">Disconnect</button>
          </template>
        </div>
      </section>

      <section v-if="statusText || busy" class="card" :class="{ active: busy }">
        <div class="card-head">
          <span class="badge">2</span>
          <h3>Status</h3>
          <span v-if="busy" class="status-pill">Working</span>
        </div>
        <p :class="['status-text', logs.at(-1)?.kind]">{{ statusText }}</p>

        <div v-if="progress.label" class="progress-block">
          <div class="progress-track">
            <div class="progress-fill" :style="{ width: percent + '%' }" />
          </div>
          <div class="progress-label">{{ progress.label }} ({{ percent }}%)</div>
        </div>

        <div v-if="slotInfo.A || slotInfo.B" class="slot-grid">
          <div v-if="slotInfo.A" class="slot-card">
            <strong>Slot A</strong>
            <template v-if="slotInfo.A.valid">
              <div>Valid: ✓</div>
              <div>Version: {{ slotInfo.A.version }}</div>
              <div>Patch: {{ slotInfo.A.patch }}</div>
            </template>
            <template v-else>
              <div>Valid: ✗</div>
              <div>Cause: {{ slotInfo.A.cause }}</div>
            </template>
          </div>
          <div v-if="slotInfo.B" class="slot-card">
            <strong>Slot B</strong>
            <template v-if="slotInfo.B.valid">
              <div>Valid: ✓</div>
              <div>Version: {{ slotInfo.B.version }}</div>
              <div>Patch: {{ slotInfo.B.patch }}</div>
            </template>
            <template v-else>
              <div>Valid: ✗</div>
              <div>Cause: {{ slotInfo.B.cause }}</div>
            </template>
          </div>
        </div>
      </section>

      <!-- Log -->
      <pre class="log"><template v-if="!logs.length">Nothing yet.</template><span
          v-for="(l, i) in logs"
          :key="i"
          :class="l.kind"
        >{{ l.text }}
</span></pre>
    </template>
  </div>
</template>

<style scoped>
.flasher { margin-top: 1rem; }

.banner {
  display: flex;
  gap: 0.85rem;
  align-items: flex-start;
  background: var(--vp-c-bg-soft);
  border: 1px solid var(--vp-c-brand-2);
  border-left: 4px solid var(--vp-c-brand-1);
  border-radius: 10px;
  padding: 0.9rem 1.1rem;
  margin: 1rem 0 1.25rem;
}
.banner-icon { width: 28px; height: 28px; flex: 0 0 auto; }
.banner-body { display: flex; flex-direction: column; gap: 0.25rem; }
.banner-body strong { font-size: 0.95rem; }
.banner-body span { font-size: 0.85rem; color: var(--vp-c-text-2); line-height: 1.5; }

.card {
  position: relative;
  background: var(--vp-c-bg-soft);
  border: 1px solid var(--vp-c-divider);
  border-radius: 12px;
  padding: 1rem 1.25rem;
  margin: 0.9rem 0;
  transition: border-color 0.2s ease, box-shadow 0.2s ease, opacity 0.2s ease, transform 0.2s ease;
}
.card.active {
  border-color: var(--vp-c-brand-1);
  box-shadow: 0 0 0 1px var(--vp-c-brand-1), 0 6px 20px -12px var(--vp-c-brand-1);
}
.card.done { opacity: 0.72; }
.card.done.active { opacity: 1; }

.card-head {
  display: flex;
  align-items: center;
  gap: 0.7rem;
  margin-bottom: 0.85rem;
}
.card-head h3 { margin: 0; font-size: 1.05rem; flex: 1; }

.badge {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 30px;
  height: 30px;
  flex: 0 0 auto;
  border-radius: 50%;
  font-size: 0.9rem;
  font-weight: 700;
  background: var(--vp-c-bg);
  border: 1px solid var(--vp-c-divider);
  color: var(--vp-c-text-2);
  transition: background 0.2s ease, color 0.2s ease, border-color 0.2s ease;
}
.card.active .badge {
  background: var(--vp-c-brand-1);
  border-color: var(--vp-c-brand-1);
  color: #fff;
}
.card.done .badge {
  background: var(--vp-c-brand-soft);
  border-color: var(--vp-c-brand-1);
  color: var(--vp-c-brand-1);
}
.badge .check { font-size: 1rem; line-height: 1; }

.status-pill {
  font-size: 0.72rem;
  font-weight: 600;
  text-transform: uppercase;
  letter-spacing: 0.04em;
  padding: 0.18rem 0.5rem;
  border-radius: 999px;
  color: var(--vp-c-brand-1);
  background: var(--vp-c-brand-soft);
}

.row { display: flex; gap: 0.75rem; flex-wrap: wrap; align-items: center; }
.device { font-weight: 600; font-size: 0.9rem; }
button {
  background: var(--vp-c-brand-1);
  color: #fff;
  border: 0;
  border-radius: 8px;
  padding: 0.55rem 1rem;
  font-weight: 600;
  cursor: pointer;
  transition: background 0.15s ease, opacity 0.15s ease;
}
button:hover:not(:disabled) { background: var(--vp-c-brand-2); }
button:disabled { opacity: 0.45; cursor: not-allowed; }
.btn-secondary {
  background: var(--vp-c-bg-soft);
  color: var(--vp-c-text-1);
  border: 1px solid var(--vp-c-divider);
}
.btn-secondary:hover:not(:disabled) { background: var(--vp-c-default-soft, var(--vp-c-bg-soft)); }

.note { font-size: 0.85rem; color: var(--vp-c-text-2); margin: 0.6rem 0 0; }

.status-text { font-size: 0.9rem; font-weight: 500; margin: 0; }
.status-text.ok { color: var(--vp-c-green-1); }
.status-text.error { color: var(--vp-c-red-1); }

.progress-block { margin-top: 0.85rem; }
.progress-track { width: 100%; height: 8px; background: var(--vp-c-divider); border-radius: 999px; overflow: hidden; }
.progress-fill { height: 100%; background: var(--vp-c-brand-1); transition: width 0.15s ease; }
.progress-label { font-size: 0.82rem; color: var(--vp-c-text-2); margin-top: 0.4rem; }

.slot-grid { display: flex; gap: 0.75rem; margin-top: 0.85rem; flex-wrap: wrap; }
.slot-card {
  flex: 1;
  min-width: 140px;
  background: var(--vp-c-bg);
  border: 1px solid var(--vp-c-divider);
  border-radius: 8px;
  padding: 0.6rem 0.85rem;
  font-size: 0.85rem;
  line-height: 1.6;
}

.log {
  background: #0c0e12;
  color: #e6e8ee;
  border: 1px solid var(--vp-c-divider);
  border-radius: 8px;
  padding: 0.85rem;
  overflow: auto;
  min-height: 160px;
  max-height: 360px;
  font-size: 0.82rem;
  line-height: 1.4;
  white-space: pre-wrap;
}
.log .ok { color: #4ade80; }
.log .error { color: #f87171; }
</style>
