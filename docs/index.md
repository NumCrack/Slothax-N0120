# Slothax N0120

## Flasher

::: warning ⚠️ Read before flashing
1. Flashing this bootloader modifies your calculator, may void its warranty, and can **leave it BRICKED** if you follow the steps wrongly, or flash bad/invalid firmware to the boot sector. Only proceed if you have experience with firmware flashing, device modification and recovery. Join our [Discord server](https://discord.gg/D8dKsYvVSR) if you need help or want to ask questions.
2. Slothax only works up to and including version 26.4.0. If your calculator is on any higher version, check out the
[NumCrack profile](https://github.com/NumCrack/) for potential newer bootloader flashers.
:::

::: danger 🚫 Do NOT use NumWorks Recovery
Never flash your calculator with NumWorks' recovery tools at https://my.numworks.com/devices/rescue#/, during or after this process. Doing so will **permanently brick your device**, with no way to recover it. If something goes wrong or if you want to re-install NumWorks' official Epsilon bootloader, stop and ask for help on our [Discord server](https://discord.gg/D8dKsYvVSR) instead.
:::

1. Plug your NumWorks N0120 into your computer with a data USB cable and put it in Rescue DFU mode (hold 6 + RESET).
2. Click **Connect calculator** and pick the device in the browser popup.
3. Press Flash bootloader below.

<ClientOnly>
  <Flasher />
</ClientOnly>

::: warning ⚠️ Slot layout after flashing
**Slot A and B are now both corrupted.** Don't try to boot them!

To install custom firmware, go to the [LibreHax flasher](https://librehax.andrei1010.dev/) and follow **steps 4 and 5** only.
:::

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

## Credits

- [Maxime](https://blog.mfriess.xyz/slothax/) for the original Slothax research this project is based on.
- The web flasher was inspired by the [Phi 2 N0115 installer](https://phi.getomega.dev/install/n0115/index.html).
