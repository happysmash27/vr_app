LDFLAGS = -lpthread -lopenxr_loader -lvulkan -lm

all: shaders testpattern_openxr

testpattern_openxr: testpattern_openxr.c
	gcc testpattern_openxr.c $(LDFLAGS) -Wall -o testpattern_openxr

shaders: col_vert_shader

col_vert_shader: col_vert.frag.glsl col_vert.vert.glsl
	glslangValidator col_vert.vert.glsl -V -o col_vert_vert.spv
	glslangValidator col_vert.frag.glsl -V -o col_vert_frag.spv

debug: testpattern_openxr.c
	gcc testpattern_openxr.c $(LDFLAGS) -Wall -g -o testpattern_openxr

clean:
	rm -f testpattern_openxr
