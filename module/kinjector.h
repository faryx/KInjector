/* KInjector: kernel-side support for the shared-library injector. */
#ifndef _KINJECTOR_H
#define _KINJECTOR_H

#include <linux/kernel.h>
#include <linux/sched.h>
#include <linux/version.h>
#include <linux/mm.h>
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 8, 0)
#define mmap_write_lock(mm) down_write(&(mm)->mmap_sem)
#define mmap_write_unlock(mm) up_write(&(mm)->mmap_sem)
#define mmap_read_lock(mm) down_read(&(mm)->mmap_sem)
#define mmap_read_unlock(mm) up_read(&(mm)->mmap_sem)
#endif
#ifndef __nocfi
#define __nocfi
#endif

#include "kinjector_uapi.h"

/* kinjector_core.c. Resolves non-exported symbols; sleepable context only. */
unsigned long kinjector_kallsyms_lookup(const char *name);
unsigned long kinjector_prot_to_vm(unsigned int prot);

/* pid == 0 means the caller. Both hold a reference (put_task_struct/mmput). */
struct task_struct *kinjector_get_task(pid_t pid);
struct mm_struct *kinjector_get_target_mm(pid_t pid);

bool kinjector_is_root(void);

/* kinjector_memory.c */
int kinjector_memory_init(void);
void kinjector_memory_exit(void);

long kinjector_memory_alloc_handle(unsigned long arg);
long kinjector_memory_free_handle(unsigned long arg);
long kinjector_memory_detach_handle(unsigned long arg);
long kinjector_memory_read_handle(unsigned long arg);
long kinjector_memory_write_handle(unsigned long arg);
long kinjector_memory_protect_handle(unsigned long arg);

/* Accessors for kinjector_maps.c; struct am_handle stays opaque here. */
struct am_handle;
struct am_handle *kinjector_memory_find_handle(struct mm_struct *mm,
					   unsigned long addr);
int kinjector_memory_handle_set_name(struct am_handle *h,
				 const char __user *user_name, u32 len);
void *kinjector_memory_handle_spec(struct am_handle *h);

/* kinjector_maps.c */
int kinjector_maps_init(void);
void kinjector_maps_exit(void);

long kinjector_maps_set_attrs_handle(unsigned long arg);
long kinjector_maps_set_process_flags_handle(unsigned long arg);

/* Per-VMA mask registry, keyed by the vm_special_mapping address (spec). */
void kinjector_mask_register(void *spec, u32 flags);
void kinjector_mask_unregister(void *spec);

struct vm_area_struct;
bool kinjector_mask_vma_hidden_from_memory(struct vm_area_struct *vma);
bool kinjector_mask_addr_hidden_from_memory(struct mm_struct *mm,
					unsigned long addr);

/* kinjector_hide.c */
int kinjector_hide_init(void);
void kinjector_hide_exit(void);

long kinjector_hide_add_handle(unsigned long arg);
long kinjector_hide_remove_handle(unsigned long arg);

/* kinjector_task_work.c */
int kinjector_task_work_init(void);
void kinjector_task_work_exit(void);
long kinjector_task_work_handle(unsigned long arg);

#endif /* _KINJECTOR_H */
