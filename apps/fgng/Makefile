APP := fgng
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
