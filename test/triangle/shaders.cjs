// node shaders.cjs <absolute path to @webgpu/glslang 0.0.15> > shaders.h
const gl = require(process.argv[2])();
const shaders = {
vertex: `#version 450
layout(location=0) out vec3 rgb;
const vec2 p[3]=vec2[](vec2(0,-0.8),vec2(0.8,0.8),vec2(-0.8,0.8));
void main(){ gl_Position=vec4(p[gl_VertexIndex],0,1); rgb=vec3(0); rgb[gl_VertexIndex]=1; }`,
fragment: `#version 450
layout(location=0) in vec3 rgb;
layout(location=0) out vec4 color;
void main(){color=vec4(rgb,1);}`
};
for(const [stage,src] of Object.entries(shaders)){
    const words=gl.compileGLSL(src,stage);
    console.log("static const uint32_t "+stage+"[]={");
    for(let i=0;i<words.length;i+=8) console.log("    "+words.slice(i,i+8).join(",")+",");
    console.log("};");
}
