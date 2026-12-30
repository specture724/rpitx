.PHONY: pift8 run_tests test clean
pift8:
	$(MAKE) -C .. ../pift8
	install -m 755 ../../pift8 ./pift8

run_tests test: pift8
	python3 check_ft8.py ./pift8
clean :
	rm -f pift8
