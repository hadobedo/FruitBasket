# make                               build phoned and every app
# make send-host PS5=<console ip>    send phoned to the console's ELF loader (port 9021)
# make send APP=<app> PS5=<ip>       send one app (apps/<app>)
# make release                       release/: FruitBasket.elf (phoned, with the FruitBasket app) + install-<app>.elf for the other apps
# make repo REPO=<dir>               update the store except Hello World (see repo-hello)
# make repo-hello REPO=<dir>         add the two-tab Hello World build to the store
# make test                          run the tests on this PC (tests/*_test.py; needs clang, numpy, Pillow)
# make test T=<name> [JOBS=n]        only the tests with <name> in their file name; n at a time (tests/run.py)
# make layout|preview|test APP=<app>  build layout, render a preview, or run an app's desktop fixture
# make check [APP=<app>] [REPO=<dir>] before a release: each served app's (or one app's) slug, version, icon and
#                                    app.json (no PS5 SDK needed); REPO: also against that repo's versions
APPS := $(notdir $(patsubst %/,%,$(dir $(wildcard apps/*/Makefile))))
PS5 ?=
APP ?=

all: host $(APPS)

host:
	$(MAKE) -C sdk

$(APPS):
	$(MAKE) -C apps/$@

send-host:
	$(MAKE) -C sdk send PS5=$(PS5)

send:
	@test -n "$(APP)" || { echo "set APP=<app>: $(APPS)"; exit 1; }
	$(MAKE) -C apps/$(APP) send PS5=$(PS5)

release: all
	mkdir -p release && cp sdk/build/phoned.elf release/FruitBasket.elf
	for a in $(filter-out fruitbasket $(NOT_SERVED),$(APPS)); do $(MAKE) -C apps/$$a release && cp apps/$$a/build/install-*.elf release/; done   # (FruitBasket: in phoned)

# Apps released on their own GitHub repos (FruityMusic, ps5-mvfg) come from their latest release: <REPO>/mirrors.json
# (FruitBasket-repo keeps the list).
# FruitBasket-repo's workflow adds those itself (hourly, or when a release asks); make repo adds them too.
# apps not served yet (built, not in the repo): mvfg_main, ps5-mvfg for Sword_PDF's main builds - waits for a main release with
# the code-caves fix (main builds crash next to FruitBasket without it). To serve it: drop it here, and point
# repo/mvfg_main.json at that release (MVFG_MAIN = --mirrors repo/mvfg_main.json)
NOT_SERVED := mvfg mvfg_main beeptest nativetest listdemo toasttest imetest starter   # not in the repo or the release
MVFG_MAIN =
# The default hello build is C only. Keep it out of the store and its version checks.
.PHONY: repo-hello
repo-hello:
	@test -n "$(REPO)" || { echo "set REPO=<repo dir>"; exit 1; }
	$(MAKE) -C apps/hello HYBRID=1 check release
	python3 sdk/tools/repo.py "$(REPO)" --mirrors apps/hello/store.json   # (outside repo/: make check treats slugs there as taken)

repo: $(APPS)
	@test -n "$(REPO)" || { echo "set REPO=<repo dir>"; exit 1; }
	$(MAKE) -C sdk   # phoned: the package "phoned" (repo/phoned.json)
	python3 sdk/tools/repo.py $(REPO) --mirrors repo/phoned.json $(if $(wildcard $(REPO)/mirrors.json),--mirrors $(REPO)/mirrors.json) $(MVFG_MAIN) $(if $(wildcard repo/local.json),--mirrors repo/local.json) $(addprefix apps/,$(filter-out hello $(NOT_SERVED),$(APPS)))

ifeq ($(strip $(APP)),)
test:
	@$(if $(T),,for app in $(dir $(wildcard apps/*/test.c)); do $(MAKE) -C $$app test || exit 1; done)
	@JOBS=$(JOBS) python3 tests/run.py $(T)

check:
	@python3 sdk/tools/check_app.py --make "$(MAKE)" $(if $(REPO),--repo $(REPO)) $(addprefix apps/,$(filter-out $(if $(REPO),hello) $(NOT_SERVED),$(APPS)))
endif

layout preview $(if $(strip $(APP)),test check): app-desktop

app-desktop:
	@test -n "$(filter $(APPS),$(APP))" || { echo "set APP=<app>: $(APPS)"; exit 1; }
	$(MAKE) -C apps/$(APP) $(filter layout preview test check,$(MAKECMDGOALS))

clean:
	$(MAKE) -C sdk clean
	for a in $(APPS); do $(MAKE) -C apps/$$a clean; done
	rm -rf release

.PHONY: all host $(APPS) send-host send release repo test check layout preview app-desktop clean
