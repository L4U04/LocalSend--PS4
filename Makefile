# LocalSend PS4 Homebrew - OpenOrbis PS4 Toolchain Makefile
TITLE       := LocalSend PS4
TITLE_ID    := LSND00001
CONTENT_ID  := IV0000-$(TITLE_ID)_00-LOCALSENDPS40000
VERSION     := 01.00

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
TOOLS       := $(TOOLCHAIN)/bin/linux

BUILD_DIR   := build
PKG_DIR     := pkg_stage
DIST_DIR    := dist

SRCS        := src/main.cpp src/localsend_server.cpp src/ps4_platform.cpp src/ps4_ui.cpp
OBJS        := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRCS))

PS4_CXX     := clang++
PS4_LD      := ld.lld

PS4_CXXFLAGS := -target x86_64-pc-freebsd9-elf -fPIC -funwind-tables \
                -O2 -std=c++17 -D__PS4__ -DUSE_SDL2 \
                -I$(TOOLCHAIN)/include -I$(TOOLCHAIN)/include/c++/v1 -Isrc

PS4_LIBS    := -lc -lc++ -lkernel -lSceSysmodule -lSceNet -lSceNetCtl \
               -lSceUserService -lScePad -lSceVideoOut -lSceAudioOut -lSDL2

PS4_LDFLAGS := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr \
               -L$(TOOLCHAIN)/lib $(TOOLCHAIN)/lib/crt1.o $(PS4_LIBS)

.PHONY: all check-sdk pkg linux clean

all: check-sdk pkg

check-sdk:
	@test -n "$(TOOLCHAIN)" || (echo "ERRO: Defina OO_PS4_TOOLCHAIN=/caminho/do/OpenOrbis"; exit 1)
	@test -f "$(TOOLCHAIN)/link.x" || (echo "ERRO: link.x nao encontrado em $(TOOLCHAIN)"; exit 1)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: src/%.cpp | $(BUILD_DIR)
	$(PS4_CXX) $(PS4_CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/localsend.oelf: $(OBJS)
	$(PS4_LD) $(OBJS) $(PS4_LDFLAGS) -o $@

$(PKG_DIR)/eboot.bin: $(BUILD_DIR)/localsend.oelf
	mkdir -p $(PKG_DIR)/sce_sys/about $(PKG_DIR)/sce_module
	$(TOOLS)/create-fself -in=$< -out=$(BUILD_DIR)/eboot.oelf --eboot=$@ --paid 0x3800000000000011

$(PKG_DIR)/sce_sys/param.sfo: | $(PKG_DIR)/eboot.bin
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_new $@
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value "$(VERSION)"
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value "gd"
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value "$(CONTENT_ID)"
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value "$(TITLE)"
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value "$(TITLE_ID)"
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value "$(VERSION)"

pkg: $(PKG_DIR)/eboot.bin $(PKG_DIR)/sce_sys/param.sfo
	mkdir -p $(DIST_DIR)
	cp sce_sys/icon0.png $(PKG_DIR)/sce_sys/icon0.png
	cp sce_sys/pic1.png $(PKG_DIR)/sce_sys/pic1.png
	cp $(TOOLCHAIN)/bin/data/right.sprx $(PKG_DIR)/sce_sys/about/right.sprx || true
	cp $(TOOLCHAIN)/lib/libc.prx $(PKG_DIR)/sce_module/libc.prx || true
	cp $(TOOLCHAIN)/lib/libSceFios2.prx $(PKG_DIR)/sce_module/libSceFios2.prx || true
	cd $(PKG_DIR) && $(TOOLS)/create-gp4 -out=../$(BUILD_DIR)/pkg.gp4 --content-id=$(CONTENT_ID) \
		--files="eboot.bin sce_sys/param.sfo sce_sys/icon0.png sce_sys/pic1.png $$(ls sce_sys/about/*.sprx sce_module/*.prx 2>/dev/null | tr '\n' ' ')"
	DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLS)/PkgTool.Core pkg_build $(BUILD_DIR)/pkg.gp4 $(DIST_DIR)
	@echo "====================================================="
	@echo " PKG gerado em: $(DIST_DIR)/$(CONTENT_ID).pkg"
	@echo "====================================================="

linux:
	mkdir -p $(BUILD_DIR)
	g++ -O2 -std=c++17 -Wall -Wextra -pthread -Isrc $(SRCS) -o $(BUILD_DIR)/localsend-ps4-linux
	@echo "Binario de teste criado: $(BUILD_DIR)/localsend-ps4-linux"

clean:
	rm -rf $(BUILD_DIR) $(PKG_DIR) $(DIST_DIR)
