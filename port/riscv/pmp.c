/* Physical memory protection. User mode may touch only what an entry allows; the kernel, in machine mode, may touch
 * everything.
 *
 *   entry 0   not in use itself: its address is where entry 1 begins
 *   entry 1   common code: read and execute
 *   entry 2   constants, right after it: read
 *   entry 3   the task's own memory: read and write
 *   entry 4   its shared region, if it has one: read and write
 *   entry 5   its device, if it has one: read and write
 *
 * Entries 0 to 2 are the same for all tasks.
 */

#include "pmp.h"

#include "csr.h"
#include "port.h"

enum { READ = 1, WRITE = 2, EXECUTE = 4, UP_TO = 1 << 3, POWER_OF_TWO = 3 << 3 };

#define COMMON ((uintptr_t)((UP_TO | READ | EXECUTE) << 8 | (UP_TO | READ) << 16))

static bool paging;

void pmp_init(void)
{
    csr_write(pmpaddr0, (uintptr_t)esc_code >> 2);
    csr_write(pmpaddr1, (uintptr_t)esc_constants >> 2);
    csr_write(pmpaddr2, (uintptr_t)esc_constants_end >> 2);
    paging = csr_read(misa) & MISA_S;
}

static uintptr_t address(struct esc_region r)
{
    return r.base >> 2 | ((r.size >> 3) - 1);
}

static uintptr_t mode(struct esc_region r)
{
    return r.size ? POWER_OF_TWO | READ | WRITE : 0;
}

void pmp_load(const struct esc_task_config *task)
{
    csr_write(pmpaddr3, address(task->memory));
    csr_write(pmpaddr4, address(task->shared));
    csr_write(pmpaddr5, address(task->device));
    uintptr_t first = COMMON | mode(task->memory) << 24;
    uintptr_t second = mode(task->shared) | mode(task->device) << 8;
#if __riscv_xlen == 64
    csr_write(pmpcfg0, first | second << 32);
#else
    csr_write(pmpcfg0, first);
    csr_write(pmpcfg1, second);
#endif
    if (paging) /* a processor that could translate addresses may have remembered the old rights */
        __asm__ volatile("sfence.vma" : : : "memory");
}
