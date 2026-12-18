# iX 26.6b

A minimal, yet functional kernel built by Ring Inc.

### Changelog
- Preserve framebuffer pixels beneath the mouse cursor when it moves
- Added PCI function detection (inspection only; no devices are initialized)
- Added a fixed-size kernel heap with allocation/free and a `heap` status command
- Renamed RTCI services to plugins and added kernel handler registration with `plugins`/`plugin <path>` commands
- Added a reusable GRUB boot menu configuration at `boot/grub/grub.cfg`
- Added clipped framebuffer fill paths and basic GUI drawing primitives; `gui-demo` supports title-bar dragging, a clickable button, and Escape-to-close
- Added a cooperative round-robin task scheduler for separate bounded vSH serial, keyboard, and mouse tasks; the PIT wakes the idle loop (no preemptive context switching)
- Routed PS/2 keyboard input through IRQ1 and a bounded ring buffer with an explicit overflow warning; serial and mouse input remain polled
- Added a registerable driver initialization framework and a root-filesystem operations interface, with RAM VFS as the default backend
- Added opt-in ATA HDD snapshot storage on a dedicated MBR type `0xDA` partition; formatting and syncing are explicit, with alternating checksum-protected generations
- Added experimental PCI RTL8139 Ethernet, DHCP auto-configuration, and `network` management commands

### Known issues
- The kernel heap is a fixed 64 KiB region; it is not backed by physical-page allocation.
- Plugins are statically registered kernel handlers, not dynamically loaded binaries.
- Paging, preemptive scheduling, and networking are planned across the 26.6 milestones; Linux driver compatibility is deferred to 27.x.
- The GUI prototype uses CPU-rendered framebuffer drawing; there is no GPU acceleration or full window manager.

### vSH
The kernel starts in vSH, its built-in command shell. Type `help` at the `vsh>` prompt to list available commands. The host-side `./run-kernel.sh --bash` option is separate and starts GNU Bash on the host.

### Experimental HDD storage
The ATA PIO driver currently supports the primary-master LBA28 disk. `run-kernel.sh` creates a persistent sparse 4 GiB raw HDD image at `build/ix-hdd.img` with a dedicated, non-overlapping MBR type `0xDA` partition on first launch; an existing image is never resized or repartitioned. An existing image at the previous filename is adopted under the iX filename without changing its contents. HDD storage does not mount or write anything during boot. Use `diskfs probe`, `diskfs format iX`, and `diskfs sync`; on a later boot, use `diskfs mount` to restore the saved VFS snapshot. `diskfs format iX` is destructive to the first 320 sectors of that partition only. The prototype keeps up to 64 VFS nodes with up to 1023 bytes of content per file; it is not a general-purpose filesystem.

The filesystem interface selects a root backend through filesystem operations; RAM VFS is initialized by default, while the experimental disk snapshot remains an opt-in import/export path rather than a mounted disk filesystem. The driver registry accepts named initialization callbacks and records each result for the existing `drivers` output.

### Experimental networking
The kernel currently supports a QEMU/PCI RTL8139 Ethernet adapter, automatically requests an IPv4 configuration using DHCP, and answers ARP for its assigned address. Use `network -h`, `network -L`, `network -GUI`, or `network -C Ethernet` to inspect or retry the wired connection. Ethernet does not use a password; Wi-Fi discovery/authentication, TCP sockets, and general application networking are not implemented yet. `run-kernel.sh` attaches a QEMU user-mode RTL8139 network device.

### Compiling

To compile, run `run-kernel.sh`

*Note: GRUB and other dependencies will need to be installed*

### Source layout
- `src/arch/x86`: x86 boot entry and assembly
- `src/kernel`: kernel initialization, utilities, heap, and scheduler
- `src/graphics`: framebuffer GUI primitives
- `src/shell`: vSH shell
- `src/legacy`: retained yBash implementation
- `src/Drivers`: device drivers, filesystem backends, and plugins

### Running Pre-compiled

To run the pre-compiled kernel, download the ISO from the `build/` directory and run it in a virtual machine such as QEMU or VirtualBox. You can also burn the ISO to a USB drive and boot from it on your physical machine.

## Suggestions and contributions are welcome! Please open an issue or submit a pull request on GitHub!