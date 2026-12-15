# KInjector — Linux 4.19 (Non-GKI Built-in) Backport

A kernel-assisted, `ptrace`-free shared-library injector for Android, backported to **non-GKI Linux 4.19** kernels (forked from [`aimardcr/akane-injector`](https://github.com/aimardcr/akane-injector)).

Loads a `.so` into a target process without `ptrace`, in-process `dlopen`, or visible file-backed artifacts in `/proc/<pid>/maps`.

---

## Why This Fork Exists

Upstream `akane-injector` targets **GKI 2.0 (kernel 5.10–6.12)** with prebuilt `.ko` modules loaded via `finit_module()`. Non-GKI **Linux 4.19** kernels:

- Have no frozen KMI and often ship with `CONFIG_MODULES=n`
- Use older kernel APIs (`mm->mmap_sem`, linked-list `mm->mmap`, `IDR`, `bool` in `task_work_add`, `kallsyms_lookup_name`) instead of `5.10+` / `6.1+` APIs (`mmap_write_lock`, `XArray`, Maple Tree `VMA_ITERATOR`, `enum task_work_notify_mode`)

This `kernel-4.19` branch backports `module/` so it compiles **directly into a 4.19 kernel tree as a built-in driver** (`drivers/kinjector/`) exposing `/dev/kinjector`, while keeping the userspace controller and runtime intact.

---

## Verified Environment

- **Device:** Xiaomi Mi 6X (`wayne`, `arm64-v8a`)
- **ROM / OS:** Android 13 (API 33)
- **Kernel:** `4.19.264` (`xiaoleGun/android_kernel_xiaomi_wayne-4.19`, `LTO_NONE`, built with Ubuntu Clang 18.1.3 + `ld.lld`)
- **Root / Hiding Stack:** BakaSU `v4.2.0-rc3` + SUSFS `v2.4.0` + KInjector built-in

---

## Components

- **`module/`**: Built-in kernel driver (`drivers/kinjector/`). Exposes `/dev/kinjector` (`0600 root:root`) and four ioctl bands:
  - **Memory**: `alloc` / `free` / `detach` / `read` / `write` / `protect` in a target `mm_struct`
  - **Maps**: Per-VMA naming and `HIDE_FROM_MEMORY` (`---p` nameless masking via `show_map_vma` kretprobe, blocking non-root `/proc/<pid>/{mem,smaps,pagemap}`, `process_vm_readv/writev`, and `mincore`)
  - **Hide**: `hide_files`, `hide_modules`, `hide_net` (`/proc/net/{tcp,tcp6,udp,udp6}`)
  - **Task Work**: `task_work_add` thread hijacking to jump to the bootstrap stub on return-to-userspace
- **`injector/controller/`**: `kinjector` CLI binary. Maps runtime + payload into the target, patches GOT entries, and triggers `task_work`.
- **`injector/runtime/`**: `libkinjector-runtime.so`. Hooks `dl_iterate_phdr`, `dladdr`, `dlopen`, `dlsym`, `dlclose`, `dlerror`, and optionally registers payloads into bionic's `solist`.
- **`injector/bootstrap/`**: `bootstrap.S` position-independent stub that spawns a worker thread to run `.init_array` and resumes the hijacked thread.
- **`injector/loader/`**: Vendored CSOLoader (in-process ELF loader).

---

## Technical Backport Changes (Linux 4.19)

| File | Upstream (5.10–6.12) | Backport (4.19) |
|------|----------------------|-----------------|
| `module/kinjector.h` | `mmap_write_lock` / `mmap_read_lock` (5.8+), `__nocfi` | Mapped to `down_write(&mm->mmap_sem)` / `down_read(&mm->mmap_sem)` for `< 5.8.0`; `__nocfi` fallback |
| `module/kinjector_core.c` | `register_kprobe()` lookup for unexported symbols | Direct `kallsyms_lookup_name()` (`<linux/kallsyms.h>`) for `< 5.7.0` |
| `module/kinjector_memory.c` | `XArray` (`DEFINE_XARRAY_ALLOC1`, `xa_*`) (4.20+) & Maple Tree `VMA_ITERATOR` (6.1+) | Replaced with `DEFINE_IDR` + `DEFINE_SPINLOCK` (`<linux/idr.h>`) and `for (vma = mm->mmap; vma; vma = vma->vm_next)` |
| `module/kinjector_task_work.c` | `task_work_add(..., enum task_work_notify_mode)` (`TWA_SIGNAL`, 5.11+) | Updated to `bool notify` (`true`) for `< 5.11.0` |
| `module/Kconfig` & `module/Makefile` | `module/Kbuild` (`obj-m`) for out-of-tree `.ko` | Added `CONFIG_KINJECTOR` (`bool`, default `y`) for built-in compilation |
| `injector/runtime/linker.c` | Undeclared `namelen` in `akl_elf_find_symbol_in_section` | Added `size_t namelen = strlen(name);` for NDK r29+ compatibility |

---

## Kernel Integration (Built-in)

1. **Copy `module/` into your 4.19 kernel tree** (remove `Kbuild` so `Makefile` is used for built-in):
   ```sh
   cp -a module /path/to/kernel/drivers/kinjector
   rm -f /path/to/kernel/drivers/kinjector/Kbuild
   ```

2. **Wire into `drivers/Makefile` and `drivers/Kconfig`:**
   ```sh
   echo 'obj-$(CONFIG_KINJECTOR) += kinjector/' >> /path/to/kernel/drivers/Makefile
   # Add before the final endmenu in /path/to/kernel/drivers/Kconfig:
   # source "drivers/kinjector/Kconfig"
   ```

3. **Enable required options in your `defconfig`:**
   ```kconfig
   CONFIG_KPROBES=y
   CONFIG_KRETPROBES=y
   CONFIG_KINJECTOR=y
   ```

4. **Compile your kernel** (if building a 4.19 tree with Clang 18, pass `KCFLAGS='-Wno-strict-prototypes'` if legacy drivers have empty parameter lists).

5. **Verify after boot:**
   ```sh
   adb shell "su -c 'ls -la /dev/kinjector && dmesg | grep kinjector'"
   ```
   Expected `dmesg` output:
   ```text
   kinjector: maps: kretprobe on show_map_vma
   kinjector: hide_files: open=1 stat=1 statx=1 access=1 readlink=1
   kinjector: hide_modules: readdir=1 modules=1
   kinjector: hide_net: tcp4=1 tcp6=1 udp4=1 udp6=1
   kinjector: hide_memory: remote_vm=1 readv=1 writev=1 smap=1 pagemap=1 mincore=1
   kinjector: loaded, /dev/kinjector ready
   ```

---

## Userspace Build (`kinjector` + `libkinjector-runtime.so`)

Because `/dev/kinjector` is built into the kernel, no `.ko` blobs need to be embedded. Generate an empty `module_blobs_table.c` and compile with Android NDK (`r26+` / tested with `r29`):

```sh
OUT=out
BLOBS="$OUT/injector/blobs"
mkdir -p "$BLOBS"

cat << 'EOF' > "$BLOBS/module_blobs_table.c"
#include "module_blobs.h"
const struct kinjector_ko_blob kinjector_ko_blobs[] = {};
const unsigned kinjector_ko_blob_count = 0;
EOF

cat << EOF > "$BLOBS/sources.mk"
KINJECTOR_BLOB_SRCS := $BLOBS/module_blobs_table.c
EOF

"$ANDROID_NDK_HOME/ndk-build" \
  NDK_PROJECT_PATH=null \
  APP_BUILD_SCRIPT=injector/Android.mk \
  NDK_APPLICATION_MK=injector/Application.mk \
  NDK_OUT="$OUT/injector/obj" \
  NDK_LIBS_OUT="$OUT/injector/libs" \
  BLOBS_DIR="$BLOBS" \
  APP_ABI=arm64-v8a
```

Outputs are generated at `out/injector/libs/arm64-v8a/{kinjector,libkinjector-runtime.so}`.

---

## Usage

Push both binaries to `/data/local/tmp/` on the device:

```sh
adb push out/injector/libs/arm64-v8a/kinjector /data/local/tmp/
adb push out/injector/libs/arm64-v8a/libkinjector-runtime.so /data/local/tmp/
adb shell chmod +x /data/local/tmp/kinjector
```

Inject a `.so` into a running process as root:

```sh
adb shell "su -c '/data/local/tmp/kinjector --pid <PID> --so /data/local/tmp/payload.so --hide-from-memory'"
```

### CLI Options

| Argument | Description |
|----------|-------------|
| `-p PID`, `--pid PID` | Required target process ID |
| `-s PATH`, `--so PATH` | Required path to the `.so` on the device |
| `-v`, `--verbose` | Verbose logging (`-vv` for debug) |
| `--hide-from-memory` | Masks payload VMA to `---p` (nameless), blocks non-root `/proc/<pid>/{mem,smaps,pagemap}`, `process_vm_readv/writev`, `mincore`, and wipes `.dynstr` + build-id post-init |
| `--register-to-solist` | Splices payload into bionic's `solist` before `.init_array` runs |

---

## Tested Results & Known Limitations (4.19.264)

- **Verified working:**
  - Lightweight custom NDK `.so` payloads (e.g. constructor hooks, native instrumentation, or [`aimardcr/ArtHook`](https://github.com/aimardcr/ArtHook) Java/ART hooking payloads) with `--hide-from-memory`: `.init_array` executes inside the target process, the process remains stable, and payload VMAs appear nameless with `---p` permissions in `/proc/<pid>/maps`.
- **Known limitations:**
  - Large multi-segment payloads such as Frida Gadget (`25–38 MB`) can trigger `strip(.dynstr): mem_protect RW failed (-ERANGE)` when `--hide-from-memory` spans split VMA boundaries, or `SIGSEGV` if `task_work` interrupts a busy UI rendering thread.
  - `hide_net` filters `/proc/net/{tcp,tcp6,udp,udp6}` reads by non-root processes, but does **not** block direct `connect()` probes to an open listening port.
  - For stealth Java/ART hooking on 4.19, pairing `kinjector` with a small native hooking library such as [`aimardcr/ArtHook`](https://github.com/aimardcr/ArtHook) is recommended.

---

## Credits

- [**aimardcr/akane-injector**](https://github.com/aimardcr/akane-injector): Original KInjector implementation for GKI 2.0
- [**CSOLoader**](https://github.com/ThePedroo/CSOLoader): Vendored in-process ELF loader (`injector/loader/`)
