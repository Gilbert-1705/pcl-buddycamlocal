# BuddyCam Local, the Prusa Connect Local extension of pcl-buddycamlocal.
#
#   make core      fetches the Prusa Connect Local source tree into .core
#                  (component library and typed client for the page)
#   make test      Go vet and tests, generator tests, manifest check
#   make check     type check of the page
#   make ui-build  builds the page into ui/dist (module.yaml at its root, the
#                  bundle under ui/). The marketplace builder runs this.
#   make release   builds the extension into release/
#
# Needs: Go 1.26, Node 22, pnpm, git, sha256sum.

CORE_REPO   ?= https://github.com/prusa3d/prusa-connect.git
CORE_COMMIT ?= v0.1.0-beta.3
# The commit that tag must point at. A tag can be moved; a checkout at any
# other commit is refused. Empty skips the check (for a hand-made .core).
CORE_SHA    ?= 8093c2177599e245d4ff8aac558e201fd8fa5dde

PNPM ?= pnpm
CORE := .core

export CI ?= true
export COREPACK_ENABLE_DOWNLOAD_PROMPT ?= 0

.PHONY: core core-sdk test check ui-build release clean

$(CORE)/sdk/go.mod:
	@if [ ! -e $(CORE) ]; then \
		git -c advice.detachedHead=false clone -q --depth 1 --branch $(CORE_COMMIT) $(CORE_REPO) $(CORE); \
	fi
	@test -f $@ || { echo "$(CORE) is there but holds no sdk/go.mod"; exit 1; }

core-sdk: $(CORE)/sdk/go.mod
	@if [ -n "$(CORE_SHA)" ]; then \
		got="$$(git -C $(CORE) rev-parse HEAD 2>/dev/null)"; \
		if [ "$$got" != "$(CORE_SHA)" ]; then \
			echo "$(CORE) is at '$$got', expected $(CORE_COMMIT) = $(CORE_SHA)"; exit 1; \
		fi; \
	fi

$(CORE)/packages/typescript/dist/index.js: | core-sdk
	cd $(CORE)/packages/typescript && $(PNPM) install --frozen-lockfile && $(PNPM) run build

$(CORE)/packages/svelte/dist/build/module.js: | core-sdk
	cd $(CORE)/packages/svelte && $(PNPM) install --frozen-lockfile && $(PNPM) run build

core: core-sdk $(CORE)/packages/typescript/dist/index.js $(CORE)/packages/svelte/dist/build/module.js

ui-build: core
	cd ui && $(PNPM) install --frozen-lockfile && $(PNPM) run build
	@test -f ui/dist/module.yaml && test -d ui/dist/ui || { echo "ui/dist lacks module.yaml or ui/"; exit 1; }

# CONF_OUT=<file> also writes a generated camera.conf for the firmware's
# parser check (see .github/workflows/ci.yml).
test: core-sdk
	go vet ./... && go test -count=1 ./...
	cd ui && node --experimental-strip-types --test src/conf.test.ts src/copy.test.ts
	cd tools/manifest-check && go run . ../../module.yaml

check: core
	cd ui && $(PNPM) install --frozen-lockfile && $(PNPM) run check

release: core
	sh scripts/pack.sh

clean:
	rm -rf release ui/dist
