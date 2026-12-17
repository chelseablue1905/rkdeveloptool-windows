# rkdeveloptool (Windows Rockusb fork)

Windows-only fork of [rockchip-linux/rkdeveloptool](https://github.com/rockchip-linux/rkdeveloptool).

This fork replaces the libusb backend with Rockchip's official Windows Rockusb
driver (`rockusb.sys`). It has **no libusb dependency** and only supports
Rockchip Rockusb devices (VID `0x2207`).

## Features

- **Pure Rockusb enumeration**: uses SetupAPI + USB Hub IOCTL
  (`IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX`) to read the real USB device
  descriptor (`bcdUSB`, VID/PID) and bus/port location, and filters devices by
  the `Rockusb` driver service.
- **Native transport**: accesses the device interface path as the control
  handle, uses `\PIPE00` / `\PIPE01` for bulk-in / bulk-out, and uses the
  driver IOCTLs for configuration (`0x00220000`) and MaskROM control downloads
  (`0x8000A000` / `0x8000A004`, corresponding to requests `0x471` / `0x472`).
- **Rockusb driver timeout handling**: retries pending bulk-in reads after the
  driver's hardcoded 5-second cancellation (`ERROR_OPERATION_ABORTED`), and uses
  a long timeout for `ddrt` (DDR memory test).
- **Commands**: `ld`, `db`, `ul`, `rl`, `wl`, `wlx`, `gpt`, `prm`, `ppt`, `ef`,
  `td`, `rd`, `cs`, `rid`, `rfi`, `rci`, `rcb`, `ddrt`, `pack`, `unpack`,
  `tagspl`.

## Requirements

- Windows 10/11 x64
- Rockchip Rockusb driver (`rockusb.sys`) installed, with the device bound to
  the `Rockusb` service (e.g. via Rockchip DriverAssitant)
- MSYS2 UCRT64 toolchain (GCC, make, autoconf, automake)
- No libusb required

## Build

Open the **MSYS2 UCRT64** terminal, then install the required packages:

```sh
pacman -S --needed autoconf automake make mingw-w64-ucrt-x86_64-gcc
```

Go to the project directory and build:

```sh
cd <path-to-rkdeveloptool-master>
./autogen.sh
./configure
make -j8
```

The result is `rkdeveloptool.exe` in the project directory. `pkg-config` and
libusb are not required.

At runtime, add `msys64\ucrt64\bin` to `PATH` (for `libgcc_s_seh-1.dll` and
`libstdc++-6.dll`), or copy those DLLs next to `rkdeveloptool.exe`.

## Usage

```text
rkdeveloptool.exe ld                    # list Rockusb devices
rkdeveloptool.exe db <loader.bin>       # download loader in MaskROM mode
rkdeveloptool.exe rci                   # read chip info
rkdeveloptool.exe rfi                   # read flash info
rkdeveloptool.exe rl <begin> <count> <file>   # read LBA sectors
rkdeveloptool.exe wl <begin> <file>           # write LBA sectors
rkdeveloptool.exe rd                    # reset device
rkdeveloptool.exe ddrt [mask] [loop]    # DDR memory test (TEST_EXTEND)
```

Run `rkdeveloptool.exe -h` for the full command list.

## Notes

- MaskROM vs Loader mode is determined from `bcdUSB & 1` of the real device
  descriptor obtained through Hub IOCTL.
- Set `ROCKUSB_DEBUG=1` in the same terminal session to dump bulk-in/bulk-out
  data for debugging.
- If a previous session was interrupted abnormally and transfers time out,
  power-cycle the device and re-enter MaskROM/Loader mode.

## License

GPL-2.0+ (see `license.txt`). Original project by Rockchip Electronics Co., Ltd.
