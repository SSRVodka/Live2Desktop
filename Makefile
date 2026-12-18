ifeq ($(OS),Windows_NT)
	RM = rd /s /q
	MKDIR = mkdir
	CP = copy
	BUILD_DIR_WIN = $(subst /,\,$(BUILD_DIR))
	CMAKE_FLAGS = -DBUILD_SHARED_LIBS=OFF
else
	RM = rm -rf
	MKDIR = mkdir -p
	CP = cp
endif

APP_NAME=Live2Desktop
# debug
# CMAKE_FLAGS += -DDEBUG=ON
# CMAKE_BUILD_FLAGS += --config Debug
# release
CMAKE_BUILD_FLAGS += --config Release --parallel 4
BUILD_DIR := build
PACK_DIR := pack

all: help

help:
	@echo "Usage: make [target]"
	@echo "Targets:"
	@echo "  build         - compile project"
	@echo "  clean         - clean output files"
	@echo "  help          - print this message"
	@echo "  pack          - stage a Linux package"

build:
	@cmake -B $(BUILD_DIR) $(CMAKE_FLAGS)
	@cmake --build $(BUILD_DIR) ${CMAKE_BUILD_FLAGS}

clean:
ifeq ($(OS),Windows_NT)
	@if exist "$(BUILD_DIR_WIN)" $(RM) "$(BUILD_DIR_WIN)"
else
	@$(RM) $(BUILD_DIR)
endif

pack: build
ifeq ($(OS),Windows_NT)
	@echo "[ERROR] pack not supported on Windows"
else
	$(RM) $(PACK_DIR)
	# copying binaries & configurations
	$(MKDIR) $(PACK_DIR)/usr/bin $(PACK_DIR)/usr/lib $(PACK_DIR)/usr/share
	$(MKDIR) $(PACK_DIR)/usr/share/applications $(PACK_DIR)/usr/share/icons/hicolor/128x128/apps
	$(CP) misc/${APP_NAME}.desktop $(PACK_DIR)/usr/share/applications/
	$(CP) misc/icons/${APP_NAME}.ico $(PACK_DIR)/usr/share/icons/hicolor/128x128/apps/
	$(CP) misc/icons/${APP_NAME}.png $(PACK_DIR)
	cmake --install $(BUILD_DIR) --component Desktop --prefix $(PACK_DIR)/usr
endif

.PHONY: all build clean help pack
