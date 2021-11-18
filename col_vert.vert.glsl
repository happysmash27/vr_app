#version 460

//Floating-point vec4 vertex positions because our coordinates are between -1 and 1
layout(location=0) in vec4 in_vertex;
//Page 24 of GLSLangSpec.4.60.pdf, this is an three-component unsigned integer vector
layout(location=1) in uvec4 in_vertcol;
//Linking out to the subsequent stage
layout(location=0) out vec4 out_vertcol;

void main(){
     gl_Position = in_vertex;
     out_vertcol=in_vertcol/255;
}
