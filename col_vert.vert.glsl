#version 460

//model matrix, to position our model

//Floating-point vec4 vertex positions because our coordinates are between -1 and 1
in layout(location=0) vec4 in_vertex;
//Page 24 of GLSLangSpec.4.60.pdf, this is an three-component unsigned integer vector
in layout(location=1) uvec4 in_vertcol;
//Model matrix for this model
//Uniform layout because this does not change within the draw call
//Rather, for each object, we will have either 1 model matrix per frame, or 1 model matrix in total if the object is static.
//Rather than updating every single time a frame is rendered, it will only be updated when needed: When loading a new scene, or when we are too near the end of the buffer.
//In the future, this may be implemented by having 3 model matrix arrays, one for the present second, one for the future second, and one for the past second. Which array to use, and the index of the matrix to use in the array, would be determined by push constants. 
//This would allow for smooth playback without having to update the matrices all the time. It will only need to be updated once we reach the end of the array, in which case:
//- If we are going into a future array, the previous future array will be the new present array, the previous present array will be the new past array, and the previous past array will be overwritten with the new future array.
//- If we are going into a past array, the previous past array will be the new present array, the previous present array will be the new future array, and the previous future array will be overwritten with the new past array.
//- For going twice future or past, only one array will be kept instead of 2.
//- For going longer, all arrays will be written anew.
//Only once per second will this be needed, rather than once per frame. And, we will have an entire second to update the entire array, rather than needing to do it on-demand, since the shader will use the other arrays in the meantime.
//We limit to only 1 second in order to not use too much memory. This allows using megabytes for thousands of objects instead of tens of gigabytes for an hour-long movie.
//To further optimise for huge amounts of objects, it may be necessary to store animations only for values that actually change, e.g, only position and rotation for a train whose scale remains constant.
//At that point of millions of objects, though, one begins to worry about actual storage and bandwidth limits of storing the coordinates of that many, and it will probably need to be stored every frame for that many, as what else would create so many objects other than a simulation?
//Blender GLTF exporter appears to export everything frame-by-frame, and it would be complicated to implement anything else in-shader, so that is why we take a frame-by-frame approach at first
//uniform layout(binding=0) mat4 model;

//View-projection matrix to multiply by each model for our model-view-projection matrix
//push_constant layout because we will need to update this every time
//uniform layout(push_constant) mat4 view_projection;

//For now just use a push constant for both
uniform layout(push_constant) mvp_type {
     mat4 view_projection;
     mat4 model;
} mvp;


//Linking out to the subsequent stage
out layout(location=0) vec4 out_vertcol;

void main(){
     gl_Position = mvp.view_projection * mvp.model * in_vertex;
     out_vertcol = in_vertcol/255;
}
