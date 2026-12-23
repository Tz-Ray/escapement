/* The machine this port runs on: `virt` of QEMU. For another board, change this, virt.c, clock.c and link.ld. */
#ifndef VIRT_H
#define VIRT_H

#include <stdint.h>

#define VIRT_FINISHER 0x00100000
#define VIRT_CLINT 0x02000000
#define VIRT_PLIC 0x0c000000
#define VIRT_UART 0x10000000
#define VIRT_RAM 0x80000000

#define VIRT_UART_SOURCE 10

/* Writes to the UART and waits until it has taken the character, but not for ever: a driver may have it in a bad state. */
void virt_put(char c);

/* Ends QEMU with this exit status, 0 to 255. */
_Noreturn void virt_exit(uint32_t status);

/* The interrupt controller. All sources are off at first. */
void virt_interrupts_init(void);
void virt_interrupt_enable(uint32_t source);
/* The source of a waiting interrupt, which is off from now on; 0 if there is none. */
uint32_t virt_interrupt_claim(void);

#endif
