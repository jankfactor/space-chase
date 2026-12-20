# The name of the program
PROJNAME = SpaceChase

# Build configuration
export ELFOBJECTTYPE ?= HARDFPU
export OPTIMIZE ?= yes

# Set compiler flags based on ELFOBJECTTYPE (matching OSLib build system)
ifeq ($(OPTIMIZE),yes)
OPTFLAGS = -O2
else
OPTFLAGS = -g
endif

ifeq ($(ELFOBJECTTYPE),SOFTFPU)
CFLAGS = $(OPTFLAGS) -mfloat-abi=soft
else ifeq ($(ELFOBJECTTYPE),HARDFPU)
CFLAGS = $(OPTFLAGS) -mlibscl
else ifeq ($(ELFOBJECTTYPE),MODULE)
CFLAGS = $(OPTFLAGS) -mmodule
else
$(error Unknown ELFOBJECTTYPE value, possible values are SOFTFPU, HARDFPU and MODULE)
endif

CFLAGS += -std=c99 -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion

#------------------------------------------------------------------------
# Paths & directories
SRCDIR := ./
OBJDIR := ./obj
DEPDIR := $(OBJDIR)/.deps

# Include paths
INCLUDES := -I$(GCCSDK_INSTALL_ENV)/include

# Libraries and linking
LIBS := -lm
LDFLAGS := -L$(GCCSDK_INSTALL_ENV)/lib -static

# Source files (.c or .s)
SRCFILES ?= main.c game_flow.c jankfactor.c intro.c outro.c mission.c gameover.c warp.c game3d.c intercom.c math3d.c font.c palette.c entity.c ai.c missile.c asm/poly.s asm/utils.s asm/blit.s asm/fast_poly.s asm/fillcircle.s asm/line.s meshes_data.c render.c lines.c utils.c

ifeq ($(strip $(SRCFILES)),)
$(error SRCFILES is empty. Use the build script which passes this in.)
endif

# Generate object and dependency file names
OBJFILES = $(patsubst %.c,$(OBJDIR)/%.o,$(patsubst %.s,$(OBJDIR)/%.o,$(SRCFILES)))
DEPFILES = $(patsubst %.c,$(DEPDIR)/%.d,$(filter %.c,$(SRCFILES)))

# Header files for dependency tracking
HEADERS = $(wildcard *.h)

#------------------------------------------------------------------------
# Tools
GCC = $(wildcard $(GCCSDK_INSTALL_CROSSBIN)/*gcc)
RM = rm -f
MKDIR_P = mkdir -p

#------------------------------------------------------------------------
# Targets

# Default target
all: ../!$(PROJNAME)/!RunImage,ff8

# Debug build target
debug: OPTIMIZE = no
debug: clean all

# Release build target  
release: OPTIMIZE = yes
release: clean all

# Create directories if they don't exist
$(OBJDIR) $(DEPDIR):
	$(MKDIR_P) $@

# Link the ELF object files into an AIF executable
../!$(PROJNAME)/!RunImage,ff8: $(OBJFILES)
	$(GCC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LIBS)

# Pattern rule for C sources with dependency generation
$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJDIR) $(DEPDIR)
	$(MKDIR_P) $(dir $@)
	$(GCC) -c $(CFLAGS) $(INCLUDES) -MMD -MP -MF $(DEPDIR)/$*.d $< -o $@

# Pattern rule for assembly sources
$(OBJDIR)/%.o: $(SRCDIR)/%.s | $(OBJDIR)
	$(MKDIR_P) $(dir $@)
	$(GCC) -c $(CFLAGS) $(INCLUDES) $< -o $@

# Include dependency files if they exist
-include $(DEPFILES)

# Clean target
clean:
	$(RM) ../!$(PROJNAME)/!RunImage,ff8
	rm -rf $(OBJDIR)

# Force rebuild of all targets
rebuild: clean all

# Show build configuration
show-config:
	@echo "Project: $(PROJNAME)"
	@echo "ELFOBJECTTYPE: $(ELFOBJECTTYPE)"
	@echo "OPTIMIZE: $(OPTIMIZE)" 
	@echo "CFLAGS: $(CFLAGS)"
	@echo "Compiler: $(GCC)"

.PHONY: all debug release clean rebuild show-config
