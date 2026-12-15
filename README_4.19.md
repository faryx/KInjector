# KInjector — Linux 4.19 (Non-GKI Built-in) Backport

Backport of `module/` and userspace build instructions for **non-GKI Linux 4.19** kernels (tested on Xiaomi Mi 6X `wayne`, kernel `4.19.264`, Android 13).

Because non-GKI 4.19 kernels do not have a frozen KMI and often disable `CONFIG_MODULES`, this branch integrates `module/` directly into the kernel tree as a **built-in** driver (`drivers/kinjector/`) exposing `/dev/kinjector`.

---

## Summary of 4.19 Backport Changes

1. **`module/kinjector.h`**
   - Added `<linux/version.h>` and `<linux/mm.h>` compatibility macros for `< 5.8.0`:
     - `mmap_write_lock(mm)` / `mmap_write_unlock(mm)` -> `down_write(&(mm)->mmap_sem)` / `up_write(&(mm)->mmap_sem)`
     - `mmap_read_lock(mm)` / `mmap_read_unlock(mm)` -> `down_read(&(mm)->mmap_sem)` / `up_read(&(mm)->mmap_sem)`
   - Defined `__nocfi` as empty when not provided by the 4.19 toolchain/kernel headers.

2. **`module/kinjector_core.c`**
   - For `< 5.7.0`, `kinjector_kallsyms_lookup()` uses `kallsyms_lookup_name()` directly (`<linux/kallsyms.h>`) instead of `register_kprobe()`.

3. **`module/kinjector_memory.c`**
   - Replaced Linux 4.20+ `XArray` (`DEFINE_XARRAY_ALLOC1`, `xa_alloc`, `xa_erase`, `xa_for_each`, `xa_destroy`) with `DEFINE_IDR(am_handles)` + `DEFINE_SPINLOCK(am_handles_lock)` (`<linux/idr.h>`).
   - Replaced Linux 6.1+ Maple Tree `VMA_ITERATOR` / `for_each_vma` with `for (vma = mm->mmap; vma; vma = vma->vm_next)` for `< 6.1.0`.

4. **`module/kinjector_task_work.c`**
   - Updated `task_work_add` signature for `< 5.11.0`: `bool notify` (`true`) instead of `enum task_work_notify_mode` (`TWA_SIGNAL`).

5. **`module/Kconfig` & `module/Makefile`**
   - Added `CONFIG_KINJECTOR` (`bool`, default `y`) for built-in compilation inside `drivers/kinjector/`.
   - *(Note: `module/Kbuild` from upstream forces `obj-m` and is removed/unused when integrating as built-in under `drivers/kinjector/`).*

6. **`injector/runtime/linker.c`**
   - Added missing `size_t namelen = strlen(name);` in `akl_elf_find_symbol_in_section()` for NDK r29 compatibility.

---

## Kernel Integration (Built-in)

1. Copy `module/` into your kernel tree (without `Kbuild` if present):
   ```sh
   cp -a module /path/to/kernel/drivers/kinjector
   rm -f /path/to/kernel/drivers/kinjector/Kbuild
   ```

2. Hook into `drivers/Makefile` and `drivers/Kconfig`:
   ```sh
   echo 'obj-$(CONFIG_KINJECTOR) += kinjector/' >> drivers/Makefile
   # Add before the final endmenu in drivers/Kconfig:
   # source "drivers/kinjector/Kconfig"
   ```

3. Enable required options in your `defconfig`:
   ```kconfig
   CONFIG_KPROBES=y
   CONFIG_KRETPROBES=y
   CONFIG_KINJECTOR=y
   ```

4. Build the kernel (with Clang 18, pass `KCFLAGS='-Wno-strict-prototypes'` if your 4.19 tree has legacy empty-arg prototypes).

---

## Userspace Build (`kinjector` + `libkinjector-runtime.so`)

Since `/dev/kinjector` is built into the kernel, no `.ko` blobs need to be embedded. Generate an empty `module_blobs_table.c` and build with `ndk-build`:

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

Push `kinjector` and `libkinjector-runtime.so` to `/data/local/tmp/` on the device and run as root:

```sh
su -c '/data/local/tmp/kinjector --pid <PID> --so /data/local/tmp/payload.so --hide-from-memory'
```

---

## Tested Status & Known Limitations (Kernel 4.19.264)

- **Verified working:**
  - `/dev/kinjector` initialization (`show_map_vma` kretprobe, `hide_files`, `hide_modules`, `hide_net`, `hide_memory`).
  - Injecting lightweight custom `.so` payloads (e.g. NDK shared libraries or `ArtHook`-based payloads) with `--hide-from-memory` (constructor executes, process stays alive, VMA masked to `---p` nameless in `/proc/<pid>/maps`).
- **Known limitations:**
  - Large multi-segment payloads such as Frida Gadget (`16.6.6` / `17.31.0`) may hit `strip(.dynstr): mem_protect RW failed (-ERANGE)` when `--hide-from-memory` spans split VMA boundaries, or UI-thread `SIGSEGV` when `task_work` interrupts an active rendering thread.
  - For stealth Java/ART hooking on 4.19, pairing `kinjector` with a small native payload such as [`aimardcr/ArtHook`](https://github.com/aimardcr/ArtHook) is recommended over Frida Gadget.
