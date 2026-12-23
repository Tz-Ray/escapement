#include "virt.h"

static volatile uint32_t *word(uintptr_t address)
{
    return (volatile uint32_t *)address;
}

void virt_put(char c)
{
    volatile uint8_t *uart = (volatile uint8_t *)VIRT_UART;
    for (int i = 0; i < 1000000 && !(uart[5] & 0x20); i++)
        ;
    uart[0] = (uint8_t)c;
}

void virt_exit(uint32_t status)
{
    /* Two different words, because QEMU takes a failure with code 0 for a success. */
    *word(VIRT_FINISHER) = status ? status << 16 | 0x3333 : 0x5555;
    for (;;)
        __asm__ volatile("wfi");
}

/* The registers for hart 0 in machine mode. */
static volatile uint32_t *priority_of(uint32_t source)
{
    return word(VIRT_PLIC + 4 * source);
}

static volatile uint32_t *enable_bits(uint32_t source)
{
    return word(VIRT_PLIC + 0x2000 + 4 * (source / 32));
}

#define THRESHOLD word(VIRT_PLIC + 0x200000)
#define CLAIM word(VIRT_PLIC + 0x200004)

void virt_interrupts_init(void)
{
    for (uint32_t source = 0; source < 96; source += 32)
        *enable_bits(source) = 0;
    *THRESHOLD = 0;
}

void virt_interrupt_enable(uint32_t source)
{
    *priority_of(source) = 1;
    *enable_bits(source) |= UINT32_C(1) << source % 32;
    /* Tells the controller that the last interrupt is dealt with; until then it holds back the next. This comes last because
     * it is ignored for a source that is off. */
    *CLAIM = source;
}

uint32_t virt_interrupt_claim(void)
{
    uint32_t source = *CLAIM;
    if (source)
        *enable_bits(source) &= ~(UINT32_C(1) << source % 32);
    return source;
}
