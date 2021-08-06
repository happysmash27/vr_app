LDFLAGS = -lpthread -lopenxr_loader -lvulkan

all: testpattern_openxr

testpattern_openxr: testpattern_openxr.c
	gcc testpattern_openxr.c $(LDFLAGS) -o testpattern_openxr

clean:
	rm -f testpattern_openxr
