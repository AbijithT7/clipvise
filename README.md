> **Note:** This project is no longer actively developed. The code and releases stay available.

# clipvise

**"Your files are too powerful."** Drop the video into the vise, and it comes out just under the limit of Discord, Gmail or GitHub.

![A video of a sunset, squeezed between the jaws of a vise](docs/window.png)

- Choose 10, 25, 50, 100 or 500 MB. It works out size, frame rate and quality from the length, and if the result is still too large, it tries again until it fits
- One small file for Windows 10 and 11. No installer, no ffmpeg, no account, no watermark
- Your video never leaves the computer, and the original stays as it is
- Videos from phones, held any way, come out upright
- When it is done: **Copy the video**, then Ctrl+V in the chat

[**Download clipvise.exe**](https://github.com/z00mggwp/clipvise/releases/latest)

Windows may warn about it, because the file is not signed. It is built by GitHub from this code, and `SHA256SUMS` lets you check it.

With [Scoop](https://scoop.sh):

```
scoop bucket add z00 https://github.com/z00mggwp/scoop-bucket
scoop install z00/clipvise
```

## Without the window

```
clipvise --limit 10 holiday.mp4
```

prints the name of the new file. The exit code is 0 if it worked and 1 if not. Any number of MB will do. A program with a window does not make the console wait: use `start /wait clipvise ...` in cmd, or `Start-Process -Wait` in PowerShell.

## Good to know

- 1 MB is 1,000,000 bytes here, so the result is under the limit however a site counts
- When a video is too long for a limit, clipvise says how much would fit instead of handing you mush
- It reads what Windows reads: MP4, MOV, MKV, WMV, AVI. For HEVC clips from newer phones, Windows needs the HEVC Video Extensions from the Microsoft Store
- The result is H.264 with AAC sound, which plays everywhere. HDR videos lose their HDR
- The N editions of Windows need the Media Feature Pack

## Build

Visual Studio 2022 with C++, then `cmake -B build -A x64` and `cmake --build build --config Release`. `clipvise --info file` prints what Windows knows about a video, which helps in bug reports. `tests\real.ps1` shrinks real videos and compares them with the original; it needs ffmpeg.

MIT License
