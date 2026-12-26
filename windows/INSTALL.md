# Mousiki on Windows (unofficial)

A native Windows version of [Mousiki](https://github.com/itzender5820/mousiki) by itzender5820.

## Easy install
1. Download `Mousiki-Easy-Setup.zip` from this fork's **Releases** page.
2. Right-click it and choose **Extract All**.
3. Double-click **Install**. If Windows says "Windows protected your PC", click **More info**, then **Run anyway**.
4. Wait for **Done!**, then open **Mousiki** from your desktop.

The installer also downloads `yt-dlp` and `ffmpeg`. No admin rights are needed.

## Using it
| Key | Action |
| --- | --- |
| `/` | Search your songs |
| `/s:song name` | Search online |
| `Enter` | Play |
| `p` | Pause |
| `n` / `b` | Next / previous |
| `y` | Keep a streamed song |
| `?` | All keys |
| `q` | Quit |

Put your music in your **Music** folder. To remove the app, run **Uninstall** from the extracted folder.

## Problems
- **Online search finds nothing:** run the installer again. It fetches the newest `yt-dlp`.
- **Still broken:** send `%USERPROFILE%\.cache\mousiki\logs\console.log` with your report.

## Build from source
1. Install [MSYS2](https://www.msys2.org) and open the **UCRT64** terminal.
2. In the project folder, run `bash windows/build.sh`.
3. Run `./build-win/mousiki.exe` from that terminal. It also needs `ffmpeg` and `yt-dlp` on PATH.

## Making a release
Zip the files in `windows/installer/` together with `mousiki.exe`, `LICENSE` and `NOTICE`.

## Status
The `test_housekeeping_and_regressions` test fails in this fork, because it forbids a Windows branch in `CMakeLists.txt`.
