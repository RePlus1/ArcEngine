$input v_texcoord0, v_normal, v_worldPosition
#include <bgfx_shader.sh>
SAMPLER2D(s_spriteTexture, 0);
uniform vec4 u_meshColor;
uniform vec4 u_meshOptions;
#include "lighting.sh"
vec3 toLinear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3_splat(2.4)), step(vec3_splat(0.04045), c)); }
vec3 toDisplay(vec3 c) { c=max(c,vec3_splat(0.0)); return mix(c*12.92,1.055*pow(c,vec3_splat(1.0/2.4))-0.055,step(vec3_splat(0.0031308),c)); }
void main()
{
    vec4 texel=texture2D(s_spriteTexture,v_texcoord0);
    float alpha=texel.a*u_meshColor.a;
    if(u_meshOptions.y<0.5)alpha=1.0;
    if(alpha<u_meshOptions.x)discard;
    vec3 base=toLinear(texel.rgb)*u_meshColor.rgb;
    vec3 color=toDisplay(u_surface.z<0.5?base:shadeSurface(base,v_texcoord0,v_worldPosition,v_normal));
    if(u_meshOptions.z>0.5)color=normalize(v_normal)*0.5+0.5;
    gl_FragColor=vec4(color,alpha);
}
