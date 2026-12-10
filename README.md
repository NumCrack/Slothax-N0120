# Slothax N0120

_Based on [Slothax](https://blog.mfriess.xyz/slothax/) by Maxime._

A toolset for replacing the bootloader on the **NumWorks N0120** calculator, from Epsilon version 16.x - 26.4.0.

It has two parts:

| Folder | What it does |
|--------|--------------|
| [`docs/`](docs/) | VitePress documentation site with a browser-based DFU flasher to run Slothax |
| [`overwrite_bootloader/`](overwrite_bootloader/) | Bare-metal C++ firmware that runs on the calculator and rewrites internal flash with your own bootloader |

---

## Web flasher (docs site)

The docs site serves a one-page flasher that lets a user flash the overwrite_bootloader slot directly from the browser.

### Prerequisites

- Node.js and [pnpm](https://pnpm.io/)
- A Chromium-based browser (Chrome, Edge) for WebUSB

### Development

```sh
cd docs
pnpm install
pnpm dev
```

### Build

```sh
cd docs
pnpm build
```

The built site is in `docs/.vitepress/dist/`.

---

## On-device bootloader overwriter

See [`overwrite_bootloader/README.md`](overwrite_bootloader/README.md) for full build instructions.

---

## Credits

- [Maxime](https://blog.mfriess.xyz/slothax/) for the original Slothax research this project is based on.
- The web flasher was inspired by the [Phi 2 N0115 installer](https://phi.getomega.dev/install/n0115/index.html).
