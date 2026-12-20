###############################################################################
# Setting up ArchieSDK
ifeq ($(strip $(ARCHIESDK)),)
$(error "ARCHIESDK was not found in your environment. please export ARCHIESDK")
endif
include $(ARCHIESDK)/config.mk
###############################################################################

# Project configuration
APPNAME = !RunImage
PROJNAME = SpaceChase

# Directories
SRCDIR := ./
OBJDIR := ./obj
DEPDIR := $(OBJDIR)/.deps
TARGETDIR := ../!$(PROJNAME)

# Source files (.c or .s)
SRCFILES ?= main.c game_flow.c jankfactor.c intro.c outro.c mission.c gameover.c warp.c game3d.c intercom.c math3d.c font.c palette.c entity.c ai.c missile.c asm/poly.s asm/utils.s asm/blit.s asm/fast_poly.s asm/fillcircle.s asm/line.s meshes_data.c render.c lines.c utils.c

ifeq ($(strip $(SRCFILES)),)
$(error SRCFILES is empty. Use the build script which passes this in.)
endif

# Libraries
LIBS = -lm

# Build optimization - default to release
OPTIMIZE ?= yes

# Set optimization flags
ifeq ($(OPTIMIZE),yes)
CFLAGS += -O2
else
CFLAGS += -g
endif

CFLAGS += -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion
CFLAGS += $(BUILD_DEFINES)

# Object and dependency files
OBJFILES = $(patsubst %.c,$(OBJDIR)/%.o,$(patsubst %.s,$(OBJDIR)/%.o,$(SRCFILES)))
DEPFILES = $(patsubst %.c,$(DEPDIR)/%.d,$(filter %.c,$(SRCFILES)))

# Tools
RM = rm -f
MKDIR_P = mkdir -p

#------------------------------------------------------------------------
# Targets

# Default target
all: $(TARGETDIR)/$(APPNAME),ff8

# Debug build target
debug: OPTIMIZE = no
debug: clean all

# Release build target  
release: OPTIMIZE = yes
release: clean all

# Create directories if they don't exist
$(OBJDIR) $(DEPDIR) $(TARGETDIR):
	$(MKDIR_P) $@

# Build with separate compilation and linking for better dependency handling
$(TARGETDIR)/$(APPNAME),ff8: $(OBJFILES) | $(TARGETDIR)
	$(ARCHIECC) $(CFLAGS) -o $(TARGETDIR)/tmpProg $(OBJFILES) $(LIBS)
	$(ARCHIEOBJCOPY) -O binary $(TARGETDIR)/tmpProg $@
	$(RM) $(TARGETDIR)/tmpProg

# Pattern rule for C sources with dependency generation
$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJDIR) $(DEPDIR)
	$(MKDIR_P) $(dir $@)
	$(ARCHIECC) -c $(CFLAGS) -MMD -MP -MF $(DEPDIR)/$*.d $< -o $@

# Pattern rule for assembly sources
$(OBJDIR)/%.o: $(SRCDIR)/%.s | $(OBJDIR)
	$(MKDIR_P) $(dir $@)
	$(ARCHIECC) -c $(CFLAGS) $< -o $@

# Include dependency files if they exist
-include $(DEPFILES)

# Clean target
clean:
	$(RM) $(TARGETDIR)/$(APPNAME),ff8 $(TARGETDIR)/tmpProg
	rm -rf $(OBJDIR)

# Force rebuild of all targets
rebuild: clean all

# Show build configuration
show-config:
	@echo "Project: $(PROJNAME)"
	@echo "App Name: $(APPNAME)"
	@echo "ArchieSDK: $(ARCHIESDK)"
	@echo "OPTIMIZE: $(OPTIMIZE)" 
	@echo "CFLAGS: $(CFLAGS)"
	@echo "Compiler: $(ARCHIECC)"
	@echo "Object Copy: $(ARCHIEOBJCOPY)"

# Install/copy target (matches build.sh behavior)
install: all
	@if [ -n "$(TARGETCOPY)" ]; then \
		echo "Copying to $(TARGETCOPY)/!$(PROJNAME)"; \
		$(MKDIR_P) "$(TARGETCOPY)/!$(PROJNAME)"; \
		cp -rf $(TARGETDIR)/* "$(TARGETCOPY)/!$(PROJNAME)/"; \
	else \
		echo "TARGETCOPY not set - skipping install"; \
	fi

.PHONY: all debug release clean rebuild show-config install
