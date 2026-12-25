# make            all images for both machines, and the programs for the host
# make check      explorer, catalogue, tests in QEMU, conformance of the kernel there with the explored one, numbers in the texts
# make lander     the demonstration: a landing on Mars through radiation, see demo/lander/README.md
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

.PHONY: all images lander check check-edges check-explorer check-catalogue check-analysis check-stack check-qemu check-conformance check-claims check-lander check-page explore-large mutants mutants-kernel
all: images $(BUILD)/host/conformance $(BUILD)/host/explore

check: check-edges check-explorer check-catalogue check-analysis check-stack check-qemu check-conformance check-claims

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

$(eval $(call compile,$(1),lander,,.o,demo/lander/%.c))
$(eval $(call compile,$(1),lander,,.kernel.o,demo/lander/%.c))
$(BUILD)/$(1)/lander.elf: $(patsubst %,$(BUILD)/$(1)/standard/%.kernel.o,$(KERNEL) clock) $(patsubst %,$(BUILD)/$(1)/standard/%.o,$(USER)) $(patsubst %,$(BUILD)/$(1)/lander/%.o,flight craft control outside.kernel) port/riscv/link.ld
	$(LD_RISCV) -T port/riscv/link.ld -o $$@ $$(filter %.o,$$^)
$(eval $(call compile,$(1),lander-brain,-DBRAIN,.o,demo/lander/%.c))
$(BUILD)/$(1)/lander-brain.elf: $(patsubst %,$(BUILD)/$(1)/standard/%.kernel.o,$(KERNEL) clock) $(patsubst %,$(BUILD)/$(1)/standard/%.o,$(USER)) $(patsubst %,$(BUILD)/$(1)/lander-brain/%.o,flight brain pilot) $(patsubst %,$(BUILD)/$(1)/lander/%.o,craft control outside.kernel) port/riscv/link.ld
	$(LD_RISCV) -T port/riscv/link.ld -o $$@ $$(filter %.o,$$^)
lander: $(BUILD)/$(1)/lander.elf $(BUILD)/$(1)/lander-brain.elf

$(call objects,$(1),small,$(SMALL))
$(eval $(call compile,$(1),small,$(SMALL),.o,tests/conformance/%.c))
$(eval $(call compile,$(1),small,$(SMALL),.kernel.o,tests/conformance/%.c))
$(BUILD)/$(1)/conformance.elf: $(patsubst %,$(BUILD)/$(1)/small/%.kernel.o,$(KERNEL)) $(patsubst %,$(BUILD)/$(1)/small/%.o,image $(USER)) $(BUILD)/$(1)/small/script_clock.kernel.o port/riscv/link.ld
	$(LD_RISCV) -T port/riscv/link.ld -o $$@ $$(filter %.o,$$^)
endef
$(foreach arch,$(ARCHS),$(eval $(call machine,$(arch))))

lander: $(BUILD)/host/lander
$(BUILD)/host/lander: $(addprefix demo/lander/,host.c craft.c control.c craft.h control.h fixed.h) Makefile
	@mkdir -p $(@D)
	$(CC) -std=c11 -O2 $(WARNINGS) $(filter %.c,$^) -o $@ -lm

$(BUILD)/host/conformance: tests/conformance/host.cpp tests/conformance/script.h check/explore.cpp check/spec.hpp check/view.hpp kernel/escapement.c kernel/escapement.h Makefile
	@mkdir -p $(@D)
	$(CC) -std=c11 -O2 $(WARNINGS) $(SMALL) -c kernel/escapement.c -o $@.o
	$(CXX) -std=c++20 -O2 -Wall -Wextra -Werror $(SMALL) $< $@.o -o $@ -pthread

# Three tasks and two locks, with everything they can do; and either a semaphore or a queue, which is of length 1 or 0. With both,
# or with longer queues, there would be many more states.
EXPLORED = -DESC_TASKS=3 -DESC_LOCKS=2 -DESC_SEMAPHORES=1 -DESC_QUEUES=1 -DESC_QUEUE_LENGTH=1 -DESC_PRIORITIES=6

$(BUILD)/host/explore: check/explore.cpp check/spec.hpp check/view.hpp kernel/escapement.c kernel/escapement.h Makefile
	@mkdir -p $(@D)
	$(CC) -std=c11 -O2 $(WARNINGS) $(EXPLORED) -c kernel/escapement.c -o $@.o
	$(CXX) -std=c++20 -O2 -Wall -Wextra $(EXPLORED) $< $@.o -o $@ -pthread

# With an address checker: the kernel must not reach beyond its structure.
$(BUILD)/host/edges: check/edges.c kernel/escapement.c kernel/escapement.h Makefile
	@mkdir -p $(@D)
	$(CC) -std=c11 -O1 -g $(WARNINGS) -fsanitize=address,undefined -fno-sanitize-recover=all $(EDGES) -Ikernel check/edges.c kernel/escapement.c -o $@

EDGES = -DESC_TASKS=3 -DESC_LOCKS=2 -DESC_SEMAPHORES=2 -DESC_QUEUES=2 -DESC_QUEUE_LENGTH=2 -DESC_PRIORITIES=4

check-edges: $(BUILD)/host/edges
	$<

check-analysis:
	python3 -m unittest discover -q -s analysis -p 'test_*.py'

check-explorer: $(BUILD)/host/explore
	$< --limit 1 --length none --timeouts 0,1,ever --set 1,2,3 --stop --sleep --yield
	$< --limit 0 --length 1 --timeouts 0,1,ever --set 1,2,3 --stop --sleep --yield
	$< --limit 0 --length 0 --timeouts 0,1,ever --set 1,2,3 --stop --sleep --yield

# Four tasks and three locks: 29 779 440 states. Takes 3.5 GB of memory and half an hour or more.
explore-large: LARGE = -DESC_TASKS=4 -DESC_LOCKS=3 -DESC_SEMAPHORES=1 -DESC_QUEUES=1 -DESC_QUEUE_LENGTH=1 -DESC_PRIORITIES=6
explore-large:
	@mkdir -p $(BUILD)/host
	$(CC) -std=c11 -O2 $(WARNINGS) $(LARGE) -c kernel/escapement.c -o $(BUILD)/host/explore-large.o
	$(CXX) -std=c++20 -O2 -Wall -Wextra $(LARGE) check/explore.cpp $(BUILD)/host/explore-large.o -o $(BUILD)/host/explore-large -pthread
	$(BUILD)/host/explore-large --limit 0 --length none --timeouts 0,1,ever --set 1,2,4 --stop --most 40000000

check-catalogue:
	python3 catalogue/run.py

check-stack: images
	python3 tests/stack.py $(KERNEL_STACK) $(foreach arch,$(ARCHS),$(BUILD)/$(arch)/standard $(BUILD)/$(arch)/small)

check-qemu: images
	python3 tests/qemu/run.py --build $(BUILD)
	python3 tests/bound.py --build $(BUILD)

check-conformance: images $(BUILD)/host/conformance
	python3 tests/conformance/run.py --build $(BUILD)

check-claims:
	python3 tests/claims.py

# The lander has to land, and no task may take longer than the analysis says.
check-lander: lander
	$(BUILD)/host/lander 2000
	python3 -m unittest discover -q -s demo/lander -p 'test_*.py'
	python3 demo/lander/timing.py --seeds 1 --shifts 6,7
	python3 demo/lander/radiation.py --flights 4 --rates 0,100 --defences both
	python3 demo/lander/timing.py --image lander-brain --seeds 1 --shifts 6
	python3 demo/lander/radiation.py --image lander-brain --flights 4 --rates 0,100 --defences both

# The page with two flights is written to build/replay.html, and its controls are tried. Needs Node. README.md says that failed tasks
# stay down in the first one. In a flight in which radiation misleads the supervisor, that would not be so.
check-page: lander
	python3 demo/lander/replay.py
	grep -q "Failed tasks stay down" build/replay.html
	node --test demo/lander/replay.test.mjs

mutants: all
	python3 tests/mutants.py

# Takes an hour or so: 383 small changes to the kernel, each of which edges.c or the explorer has to notice.
mutants-kernel:
	python3 check/mutate.py

.SECONDARY:
-include $(wildcard $(BUILD)/*/*/*.d)
