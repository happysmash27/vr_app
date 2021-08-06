all: testpattern_openxr

testpattern_openxr: testpattern_openxr.c
	gcc testpattern_openxr.c -lopenxr_loader -o testpattern_openxr

clean:
	rm -f testpattern_openxr
