# Slothax N0120

## Flasher

1. Plug your NumWorks N0120 into your computer with a data USB cable and put it in Rescue DFU mode (hold 6 + RESET).
2. Click **Connect calculator** and pick the device in the browser popup.
3. Press Flash bootloader below.

::: warning
Don't unplug the calculator while it is being flashed.
:::

<ClientOnly>
  <Flasher />
</ClientOnly>

## Troubleshooting

### Linux: the calculator doesn't show up in the connect dialog

Your user needs permission to access the device. Create
`/etc/udev/rules.d/50-numworks-calculator.rules` with:

```
SUBSYSTEM=="usb", ATTR{idVendor}=="0483", ATTR{idProduct}=="a291", TAG+="uaccess"
SUBSYSTEM=="usb", ATTR{idVendor}=="0483", ATTR{idProduct}=="df11", TAG+="uaccess"
SUBSYSTEM=="usb", ATTR{idVendor}=="0483", ATTR{idProduct}=="a51a", TAG+="uaccess"
```

Then reload the rules and plug the calculator in again:

```sh
sudo udevadm control --reload-rules && sudo udevadm trigger
```

### Windows: the calculator doesn't show up in the connect dialog

On Windows, the browser can only talk to the calculator if it uses the **WinUSB** driver. If your calculator doesn't appear when you click a connect button, or connecting fails, install WinUSB with [Zadig](https://zadig.akeo.ie/):

1. Download Zadig from [zadig.akeo.ie](https://zadig.akeo.ie/) and run it (no installation needed).
2. Plug in your calculator.
3. In Zadig, open the **Options** menu and turn on **List All Devices**.
4. In the dropdown, select the calculator: **NumWorks Calculator**. Don't select any other device, because replacing the driver of something else (like your keyboard or mouse) can stop it from working.
5. Make sure the driver on the right of the green arrow is **WinUSB**, then click **Install Driver** (or **Replace Driver**).
6. Wait for it to finish, unplug and replug the calculator, then reload this page and try the step again.

### Black screen with a red LED, and the calculator isn't detected

This shouldn't happen. However, if it somehow does, your device is probably bricked. Don't try anything else: join our [Discord server](https://discord.gg/D8dKsYvVSR) and we'll help you recover it.
