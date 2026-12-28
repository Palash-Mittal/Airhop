# AIR-HOP 🐇

Share a file from your Linux terminal to your phone over Wi-Fi: run one command, scan the QR code, download. No cloud, cable or app on the phone.

Built with a small HTTP server in C and a Bash front end, as a Unix Programming mini-project.

## Features

- **QR code sharing** straight from the terminal
- **Optional PIN protection** with a random 4-digit PIN, five attempts and a one-session download token
- **SHA256 verification** when receiving on another laptop with `airhop catch`
- **Animated bunny progress bar** that tracks what the receiver has acknowledged
- **Safe receiving:** filenames are sanitised and existing files are never overwritten
- **Single delivery:** the server stops after a successful transfer

## Requirements

Linux, with `gcc`, `make`, `qrencode` and `curl`. On Debian or Ubuntu:

```bash
sudo apt install build-essential qrencode curl
```

Both devices must be on the same network.

## Usage

```bash
make

./scripts/airhop share notes.pdf          # share with a phone
./scripts/airhop share --pin notes.pdf    # require a PIN
./scripts/airhop catch http://192.168.1.5:8080/   # receive on another laptop
```

For `share`, scan the QR code with your phone. Press `Ctrl+C` to stop.

## How It Works

```text
airhop (Bash)  ──starts──▶  airhop-server (C)  ◀──HTTP──  phone / airhop catch
     │                            │
  QR code                  sha256sum (child process)
```

Unix concepts used: sockets, `fork`/`exec`, pipes, a named pipe (FIFO) for start-up signalling, signal handling and low-level file I/O.

## Project Structure

```text
├── src/            # C server: HTTP, PIN/token, pages, progress, hashing
├── scripts/airhop  # Command-line front end
├── docs/           # Synopsis and project report
└── Makefile
```

## Limitations

- Traffic is plain HTTP, not encrypted. Use it only on networks you trust.
- One file per session and one client at a time.
- Linux only.
- The `airhop` script always uses port 8080.

## Future Goals

- [ ] HTTPS support
- [ ] Share multiple files or folders
- [ ] Choose the port from the command line
- [ ] Upload from phone to laptop
- [ ] macOS support

## Team
- Palash Mittal
- Akshita Gupta
- Deepanshi Goswami
- Akansha Nagar
