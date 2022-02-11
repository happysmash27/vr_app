#version 460

//model matrix, to position our model

//Floating-point vec4 vertex positions because our coordinates are between -1 and 1
in layout(location=0) vec4 in_vertex;
//Page 24 of GLSLangSpec.4.60.pdf, this is an three-component unsigned integer vector
in layout(location=1) uvec4 in_vertcol;
//View-projection matrix to multiply by each model for our model-view-projection matrix
uniform layout(binding=0) mat4 view_projection;
//Model matrix for this model
uniform layout(binding=1) mat4 model;
//Linking out to the subsequent stage
out layout(location=0) vec4 out_vertcol;

void main(){
     gl_Position = view_projection * model * in_vertex;
     out_vertcol = in_vertcol/255;
}
