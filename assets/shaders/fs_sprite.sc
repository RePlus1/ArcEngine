$input v_color0, v_texcoord0, v_normal, v_worldPosition

#include <bgfx_shader.sh>

SAMPLER2D(s_spriteTexture, 0);
uniform vec4 u_spriteOptions;
#include "lighting.sh"

void main()
{
    if (u_spriteOptions.w > 0.5) {
        vec3 ray = normalize(v_worldPosition);
        float longitude = atan2(ray.x, -ray.z) + u_spriteOptions.x;
        vec2 uv = vec2(0.5 + longitude / 6.28318531, 0.5 - asin(clamp(ray.y,-1.0,1.0)) / 3.14159265);
        vec3 sky = texture2D(s_spriteTexture, uv).rgb;
        if (u_spriteOptions.w > 1.5) sky = materialDisplay(sky / (1.0 + sky));
        gl_FragColor = vec4(sky, 1.0);
        return;
    }
    vec4 color = texture2D(s_spriteTexture, v_texcoord0) * v_color0;
    // Depth-only caster uses the current frame alpha even for opaque sprites.
    if (u_spriteOptions.w < -0.5) {
        if (color.a <= 0.0 || color.a < u_spriteOptions.x) discard;
        gl_FragColor = vec4_splat(0.0);
        return;
    }
    if(u_spriteOptions.z>0.5&&u_spriteOptions.y<0.5)color.a=1.0;
    if (color.a < u_spriteOptions.x) discard;
    if(u_surface.z>0.5)color.rgb=materialDisplay(shadeSurface(materialLinear(texture2D(s_spriteTexture,v_texcoord0).rgb)*v_color0.rgb,v_texcoord0,v_worldPosition,v_normal));
    gl_FragColor = color;
}
