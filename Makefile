# make            all images for both machines, and the programs for the host
# make check      explorer, catalogue, tests in QEMU, and conformance of the kernel there with the explored one
# make mutants    are the tests any good? They have to notice each of a list of faults put into the port and the kernel
#
# QEMU and the linker for RISC-V are looked for in ~/.cache/escapement, where tools/fetch.sh puts them, and then in the PATH.
# Others can be given: make CC_RISCV=clang LD_RISCV=/path/to/ld.lld QEMU=/directory/with/qemu

BUILD ?= build
CACHE ?= $(HOME)/.cache/escapement
CC_RISCV ?= clang-18
LD_RISCV ?= $(firstword $(wildcard $(CACHE)/lld/usr/lib/llvm-18/bin/ld.lld) $(shell command -v ld.lld-18 ld.lld) ld.lld)
QEMU ?= $(wildcard $(CACHE)/qemu/bin)
export QEMU

ARCHS = rv32 rv64
MACHINE_rv32 = --target=riscv32-unknown-elf -march=rv32imac_zicsr -mabi=ilp32
MACHINE_rv64 = --target=riscv64-unknown-elf -march=rv64imac_zicsr -mabi=lp64

KERNEL_STACK = 2048
WARNINGS = -Wall -Wextra -Wconversion -Wno-sign-conversion -Werror
CFLAGS_RISCV = -std=c11 -O2 -g $(WARNINGS) -ffreestanding -mcmodel=medany -msmall-data-limit=0 \
    -DESC_KERNEL_STACK=$(KERNEL_STACK) -fstack-usage -MMD -MP

KERNEL = escapement port pmp virt entry
USER = begin memory print
TESTS = $(patsubst tests/qemu/%.c,%,$(wildcard tests/qemu/*.c))

# The conformance image and its counterpart on the host need the same sizes, or their structures would differ. They are small
# so that tasks get into each other's way often.
SMALL = -DESC_TASKS=6 -DESC_LOCKS=4 -DESC_SEMAPHORES=2 -DESC_QUEUES=2 -DESC_QUEUE_LENGTH=3 -DESC_PRIORITIES=8

.PHONY: all images check check-explorer check-catalogue check-stack check-qemu check-conformance mutants
all: images $(BUILD)/host/conformance $(BUILD)/host/explore

check: check-explorer check-catalogue check-stack check-qemu check-conformance

# For machine $(1) and object directory $(2), in which everything is compiled with the flags $(3): objects that end in $(4) from
# sources $(5). What runs with the kernel's rights is called *.kernel.o, and link.ld keeps it apart.
define compile
$(BUILD)/$(1)/$(2)/%$(4): $(5) Makefile
	@mkdir -p $$(@D)
	$(CC_RISCV) $(MACHINE_$(1)) $(CFLAGS_RISCV) $(3) -c $$< -o $$@
endef
define objects
$(foreach source,kernel/%.c port/riscv/%.c port/riscv/%.S,$(eval $(call compile,$(1),$(2),$(3),.kernel.o,$(source))))
$(foreach source,user/%.c user/%.S tests/qemu/%.c tests/qemu/%.S,$(eval $(call compile,$(1),$(2),$(3),.o,$(source))))
endef

define machine
$(call objects,$(1),standard,)
$(BUILD)/$(1)/registers.elf: $(BUILD)/$(1)/standard/hold.o
$(BUILD)/$(1)/%.elf: $(BUILD)/$(1)/standard/%.o $(patsubst %,$(BUILD)/$(1)/standard/%.kernel.o,$(KERNEL) clock) $(patsubst %,$(BUILD)/$(1)/standard/%.o,$(USER)) port/riscv/link.ld
	$(LD_RISCV) -T port/riscv/link.ld -o $$@ $$(filter %.o,$$^)
images: $(patsubst %,$(BUILD)/$(1)/%.elf,$(TESTS)) $(BUILD)/$(1)/conformance.elf

$(call objects,$(1),small,$(SMALL))
$(eval $(call compile,$(1),small,$(SMALL),.o,tests/conformance/%.c))
$(eval $(call compile,$(1),small,$(SMALL),.kernel.o,tests/conformance/%.c))
$(BUILD)/$(1)/conformance.elf: $(patsubst %,$(BUILD)/$(1)/small/%.kernel.o,$(KERNEL)) $(patsubst %,$(BUILD)/$(1)/small/%.o,image $(USER)) $(BUILD)/$(1)/small/script_clock.kernel.o port/riscv/link.ld
	$(LD_RISCV) -T port/riscv/link.ld -o $$@ $$(filter %.o,$$^)
endef
$(foreach arch,$(ARCHS),$(eval $(call machine,$(arch))))

$(BUILD)/host/conformance: tests/conformance/host.cpp tests/conformance/script.h check/explore.cpp check/spec.hpp check/view.hpp kernel/escapement.c kernel/escapement.h Makefile
	@mkdir -p $(@D)
	$(CC) -std=c11 -O2 $(WARNINGS) $(SMALL) -c kernel/escapement.c -o $@.o
	$(CXX) -std=c++20 -O2 -Wall -Wextra -Werror $(SMALL) $< $@.o -o $@ -pthread

# Three tasks, two locks and a semaphore, with everything they can do: more than 700 000 states.
EXPLORED = -DESC_TASKS=3 -DESC_LOCKS=2 -DESC_SEMAPHORES=1 -DESC_QUEUES=1 -DESC_QUEUE_LENGTH=1 -DESC_PRIORITIES=6

$(BUILD)/host/explore: check/explore.cpp check/spec.hpp check/view.hpp kernel/escapement.c kernel/escapement.h Makefile
	@mkdir -p $(@D)
	$(CC) -std=c11 -O2 $(WARNINGS) $(EXPLORED) -c kernel/escapement.c -o $@.o
	$(CXX) -std=c++20 -O2 -Wall -Wextra $(EXPLORED) $< $@.o -o $@ -pthread

check-explorer: $(BUILD)/host/explore
	$< --limit 1 --length 0 --timeouts 0,1,ever --set 1,2,3 --stop --sleep --yield

check-catalogue:
	python3 catalogue/run.py

check-stack: images
	python3 tests/stack.py $(KERNEL_STACK) $(foreach arch,$(ARCHS),$(BUILD)/$(arch)/standard $(BUILD)/$(arch)/small)

check-qemu: images
	python3 tests/qemu/run.py --build $(BUILD)

check-conformance: images $(BUILD)/host/conformance
	python3 tests/conformance/run.py --build $(BUILD)

mutants: all
	python3 tests/mutants.py

.SECONDARY:
-include $(wildcard $(BUILD)/*/*/*.d)
