# The tools' programs, in O (outside the repo): make -C apps/pc386/tools O=<dir> [pc|rv]
#   pc   $O/pc: the PC for the Mac (pchost.c)
#   rv   $O/rv32 and $O/rv-pc, $O/rv-calib: the same for RISC-V, and what runs it (rv32/)
O ?= /tmp/pc386
D := $(CURDIR)
PORT := $(wildcard $(D)/../port/*.c)
SRC := $(D)/pchost.c $(PORT)
VPATH := $(D):$(D)/../port:$(D)/rv32:$(D)/../../dos/main
CFL := -O2 -g -w -MMD $(EXTRA)

RVGCC ?= $(lastword $(sort $(wildcard $(HOME)/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc)))
# as components/elf_loader compiles a .so, but linked still
OPT ?= -Os
RVF := -march=rv32imafc_zicsr_zifencei -mabi=ilp32f $(OPT) -fPIC -w -MMD -ffunction-sections -fdata-sections
RVL := -march=rv32imafc_zicsr_zifencei -mabi=ilp32f -nostartfiles -static -Wl,--gc-sections -Wl,-Ttext-segment=0x10000000

pc: $(O)/pc
rv: $(O)/rv32 $(O)/rv-pc $(O)/rv-calib

$(O)/pc: $(patsubst %.c,$(O)/mac/%.o,$(notdir $(SRC)))
	$(CC) $(EXTRA) $^ -lm -o $@
$(O)/mac/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFL) -c $< -o $@
$(O)/rv32: rv32.c
	@mkdir -p $(@D)
	$(CC) -O2 -w $< -lm -o $@
$(O)/rv-pc: $(patsubst %.c,$(O)/rvo/%.o,$(notdir $(SRC)) sys.c)
	$(RVGCC) $(RVL) $^ -lm -o $@
$(O)/rv-calib: $(patsubst %,$(O)/rvo/%.o,calib xt_cpu xt_pm sys)
	$(RVGCC) $(RVL) $^ -lm -o $@
$(O)/rvo/%.o: %.c
	@mkdir -p $(@D)
	$(RVGCC) $(RVF) -c $< -o $@
.PHONY: pc rv
-include $(wildcard $(O)/mac/*.d $(O)/rvo/*.d)
