APP := fgng
# (before app.mk, whose rules read them: see FGNG's payload below)
INCLUDE_ELF  := build/ps5_fgng.elf
INCLUDE_JSON := build/ps5_fgng.json
include ../../sdk/app.mk

# the desktop test's gzip files (Python's gzip): the test page at level 9 and stored (level 0), and a big file
GZ = python3 -c "import gzip,sys; open(sys.argv[3],'wb').write(gzip.compress(open(sys.argv[2],'rb').read(), int(sys.argv[1])))"
$(B)/desktop-test: $(B)/page.gz $(B)/page0.gz $(B)/big.gz
$(B)/page.gz: test_page.html | $(B)
	$(GZ) 9 $< $@
$(B)/page0.gz: test_page.html | $(B)
	$(GZ) 0 $< $@
$(B)/big.txt: $(RT)/host.c | $(B)
	cp $< $@
$(B)/big.gz: $(B)/big.txt
	$(GZ) 6 $< $@

# make release: install-fgng.elf also carries FGNG's own payload (ps5_fgng), Swordpdf's release file, fetched from
# his GitHub release at build time (never committed) and checked against its hash. To move to a new FGNG release,
# change these three lines and "tag" for ps5_fgng in the store's mirrors.json together.
FGNG_TAG    := v1.0.0
FGNG_VER    := 1.0.0
FGNG_SHA256 := 9b79acc5b03b15d8e711c2a06d507e2817a5af99eeb4b23b517629880c884156
$(B)/ps5_fgng.elf: Makefile
	@mkdir -p $(B)
	curl -fsSL --retry 3 -o $@.part https://github.com/Swordpdf/ps5-fgng/releases/download/$(FGNG_TAG)/ps5-fg-ng-$(FGNG_VER).elf
	echo "$(FGNG_SHA256)  $@.part" | sha256sum -c --quiet
	mv $@.part $@
$(B)/ps5_fgng.json: Makefile
	@mkdir -p $(B)
	printf '%s\n' '{"slug": "ps5_fgng", "name": "FGNG payload", "version": "$(FGNG_VER)", "author": "Swordpdf",' \
	  '"description": "Frame generation for GTA VI (FrameGen NextGeneration). Starts with FruitBasket, before the game",' \
	  '"changes": "FGNG $(FGNG_VER) by Swordpdf, from github.com/Swordpdf/ps5-fgng", "kind": "payload", "start": "boot", "stop": "kill",' \
	  '"running": "name ps5-fg-ng.elf; lock /data/ps5-fg-ng/state/loader.pid; stop /data/ps5-fg-ng/stop", "update": "takeover",' \
	  '"homepage": "https://github.com/Swordpdf/ps5-fgng", "replaces": ["ps5_mvfg"]}' > $@
	python3 -c "import json,sys; json.load(open(sys.argv[1]))" $@
