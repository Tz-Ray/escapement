/* The kernel's code and constants come first, because QEMU jumps to the beginning of the RAM. Then what tasks may read, then
 * the kernel's variables, and at the end the memory of the tasks. Objects of the kernel are called *.kernel.o. */

ENTRY(_start)

SECTIONS
{
    . = 0x80000000;
    .kernel_text : { *(.boot) *.kernel.o(.text .text.*) }
    .kernel_rodata : { *.kernel.o(.rodata .rodata.*) }

    . = ALIGN(4096);
    esc_code = .;
    .text : { *(.text .text.*) }
    . = ALIGN(4096);
    esc_constants = .;
    .rodata : { *(.rodata .rodata.*) }
    . = ALIGN(4096);
    esc_constants_end = .;

    /* Up to here the image is loaded. The start code clears the rest. Nothing a task may write to lies below its own memory:
     * however far its stack grows beyond the end, it hits something forbidden. */
    esc_zero = .;
    .kernel_bss (NOLOAD) : { *.kernel.o(.bss .bss.*) }
    . = ALIGN(4096);
    esc_memory = .;
    .memory (NOLOAD) : { *(SORT_BY_ALIGNMENT(.bss.memory.*)) }
    .shared (NOLOAD) : { *(SORT_BY_ALIGNMENT(.bss.shared.*)) }
    . = ALIGN(16);
    esc_zero_end = .;

    .stray : { *(.data .data.* .bss .bss.* .sdata .sdata.* .sbss .sbss.* COMMON) }
    ASSERT(SIZEOF(.stray) == 0, "a variable is neither in an ESC_MEMORY nor in an ESC_SHARED, so no task could use it")

    /DISCARD/ : { *(.comment .note.* .eh_frame .riscv.attributes) }
}
