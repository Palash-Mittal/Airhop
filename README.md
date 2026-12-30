<div align="center">

```text
 (\_/)
 ( o.o)
 / >[]
```

# AIR-HOP 🐇

**Transferring files in Unix shouldn't be harder than the work itself.**  
*Air-Hop hops your files from a Linux terminal straight to your phone over the local network.*

Run one command. Scan the QR code. Download. No cloud, cables or mobile app.

![Platform](https://img.shields.io/badge/Platform-Linux-18181B?style=flat-square&logo=linux&logoColor=white)
![Language](https://img.shields.io/badge/Language-C%20%7C%20Bash-00599C?style=flat-square&logo=c&logoColor=white)
![Protocol](https://img.shields.io/badge/Transport-HTTP%20%28LAN%29-2563EB?style=flat-square)
![Integrity](https://img.shields.io/badge/Verification-SHA--256-4F46E5?style=flat-square)

</div>

---

## Overview

Moving a file often means juggling `scp`, network paths, cables or a cloud upload. **Air-Hop** removes that friction: one command turns your laptop into a temporary, single-delivery file server.

Built as a **Unix Programming** mini-project, it pairs a lightweight **C HTTP server** with a **Bash front end**, so it stays easy to use while putting core systems programming concepts to work underneath.

---

## Key Features 🥕

- **QR Code Sharing:** scan a code in the terminal to start downloading on your phone.
- **Session PIN Protection:** an optional random 4-digit PIN with a 5-attempt limit and a per-session download token.
- **SHA-256 Integrity Check:** `airhop catch` verifies files received on another laptop.
- **Live Bunny Progress Bar:** progress follows the bytes the receiver has acknowledged.
- **Safe by Design:** filenames are sanitised, existing files are never overwritten, and the server stops after one successful transfer.

---

## Preview

| Share with QR & PIN | Live Transfer Progress |
| :---: | :---: |
| <img src="Photos%20and%20Demos/Qr%20code%20demo.jpeg" width="380" alt="QR code and session PIN"> | <img src="Photos%20and%20Demos/Bunny%20Animation%20Demo.jpeg" width="380" alt="Bunny progress bar"> |

| Mobile PIN Prompt | Verified Laptop Download |
| :---: | :---: |
| <img src="Photos%20and%20Demos/Phone%20Interface%20Visible%20to%20user.jpeg" width="220" alt="PIN entry page on a phone"> | <img src="Photos%20and%20Demos/File%20Sharing%20Demo.jpeg" width="380" alt="SHA-256 verification success"> |

---

## Getting Started

### Prerequisites

Linux with `gcc`, `make`, `qrencode` and `curl`. Both devices must be on the same Wi-Fi/LAN.

```bash
# Debian / Ubuntu
sudo apt install build-essential qrencode curl
```

### Build

```bash
make
```

### Usage

```bash
# Share a file with a phone
./scripts/airhop share notes.pdf

# Share with a 4-digit PIN lock
./scripts/airhop share --pin notes.pdf

# Receive on another laptop (with SHA-256 verification)
./scripts/airhop catch http://192.168.1.5:8080/
```

For `share`, scan the QR code with your phone. Press `Ctrl+C` at any time to stop the server.

---

## Architecture

```text
  airhop (Bash)  ──── starts ────▶  airhop-server (C)  ◀──── HTTP ────  Phone / airhop catch
        │                                  │
     QR code                  sha256sum (child process)
```

**Unix concepts implemented:**

- TCP sockets and HTTP request handling
- `fork`/`exec` and anonymous pipes
- A named pipe (FIFO) for start-up signalling
- POSIX signal handling and low-level file I/O

---

## Project Structure

```text
├── src/                # C server (HTTP, PIN/token auth, pages, progress, hashing)
├── scripts/airhop      # Bash command-line front end
├── docs/               # Project synopsis and report
├── Photos and Demos/   # CLI and mobile screenshots
└── Makefile            # Build configuration
```

---

## Limitations

- Traffic is **plain HTTP** (unencrypted), so use it only on trusted networks.
- One file per session and one client at a time.
- Linux only, and the `airhop` script uses port `8080`.

---

## Roadmap: Next Hops 🐾

- [ ] HTTPS / TLS support
- [ ] Share multiple files or directories
- [ ] Configurable port via a CLI flag
- [ ] Upload from phone to laptop
- [ ] macOS support

---

## Team

- Palash Mittal
- Akshita Gupta
- Deepanshi Goswami
- Akansha Nagar

---

<div align="center">

```text
  (\_/)
 (=^.^=)
  (")_(")
```

**Less hassle, more hop. Happy sharing! 🐇**

</div>
