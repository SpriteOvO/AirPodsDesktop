# Local build, test and release helpers. Run on Windows from Git Bash with GNU make.
#
#   make build VCPKG_ROOT=C:/vcpkg QT_ROOT=C:/Qt/6.8.3/msvc2022_64
#   make test
#   make tag

SHELL := bash
.SHELLFLAGS := -euo pipefail -c
.DEFAULT_GOAL := build

BUILD_DIR ?= Build
CONFIG ?= RelWithDebInfo
QT_ROOT ?= C:/Qt/6.8.3/msvc2022_64
VCPKG_ROOT ?= C:/vcpkg
REMOTE ?= origin

VERSION := $(shell sed -nE 's/^[[:space:]]*VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' CMakeLists.txt | head -n 1)
TAG := v$(VERSION)
NOTES := $(BUILD_DIR)/release-notes-$(VERSION).md

.PHONY: configure build test check-release tag

configure:
	cmake -S . -B "$(BUILD_DIR)" -G "Visual Studio 17 2022" -A x64 \
		-DCMAKE_TOOLCHAIN_FILE="$(VCPKG_ROOT)/scripts/buildsystems/vcpkg.cmake" \
		-DCMAKE_PREFIX_PATH="$(QT_ROOT)" \
		-DAPD_BUILD_TESTS=ON

build: configure
	cmake --build "$(BUILD_DIR)" --config "$(CONFIG)"

test: build
	ctest --test-dir "$(BUILD_DIR)" -C "$(CONFIG)" --output-on-failure

check-release:
	@[[ -n "$(VERSION)" ]] || { echo "No version found in CMakeLists.txt." >&2; exit 1; }
	@[[ -z "$$(git status --porcelain)" ]] || { echo "The working tree is not clean." >&2; exit 1; }
	@! git rev-parse -q --verify "refs/tags/$(TAG)" >/dev/null || { echo "Tag $(TAG) exists." >&2; exit 1; }
	@remote_tag="$$(git ls-remote --tags "$(REMOTE)" "refs/tags/$(TAG)")"; \
		[[ -z "$$remote_tag" ]] || { echo "Tag $(TAG) exists on $(REMOTE)." >&2; exit 1; }
	@gh auth status >/dev/null
	@mkdir -p "$(BUILD_DIR)"
	@awk -v version="$(VERSION)" \
		'index($$0, "## [" version "]") == 1 { found = 1; next } /^## / { found = 0 } found' \
		CHANGELOG.md > "$(NOTES)"
	@grep -q '[^[:space:]]' "$(NOTES)" || { echo "CHANGELOG.md has no section for $(VERSION)." >&2; exit 1; }

# The pushed tag starts the Windows workflow, which builds the assets and creates the draft release.
# This target waits for it and fills in the notes. Publish the draft after testing its assets, see
# Docs/Release.md. If the workflow fails, the tag is removed again.
tag: check-release test
	@repo="$$(git remote get-url "$(REMOTE)" | sed -E 's#^(https://github\.com/|git@github\.com:)##; s#\.git$$##')"; \
	git tag -a "$(TAG)" -m "Release $(TAG)"; \
	undo() { \
		echo "Release failed, removing $(TAG)." >&2; \
		gh release delete "$(TAG)" --repo "$$repo" --yes 2>/dev/null || true; \
		git push "$(REMOTE)" ":refs/tags/$(TAG)" 2>/dev/null || true; \
		git tag -d "$(TAG)"; \
	}; \
	trap undo ERR; \
	git push "$(REMOTE)" "refs/tags/$(TAG)"; \
	run=""; \
	for _ in {1..30}; do \
		run="$$(gh run list --repo "$$repo" --workflow windows.yml --branch "$(TAG)" --limit 1 --json databaseId --jq '.[].databaseId')"; \
		if [[ -n "$$run" ]]; then break; fi; \
		sleep 5; \
	done; \
	[[ -n "$$run" ]]; \
	gh run watch "$$run" --repo "$$repo" --exit-status; \
	gh release edit "$(TAG)" --repo "$$repo" --notes-file "$(NOTES)"
