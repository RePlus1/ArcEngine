$input a_position, a_color0, a_texcoord0
$output v_color0, v_texcoord0, v_normal, v_worldPosition

#include <bgfx_shader.sh>
uniform mat4 u_skinWorldNormal;
uniform vec4 u_spriteOptions;

void main()
{
    if (u_spriteOptions.w > 0.5) {
        gl_Position = vec4(a_position.xy, 0.0, 1.0);
        vec3 ray = mul(u_invProj, vec4(a_position.xy, 0.5, 1.0)).xyz;
        if (u_spriteOptions.y > 0.5) ray = vec3(a_position.x*u_spriteOptions.z, a_position.y, -1.0);
        v_worldPosition = mul(u_invView, vec4(ray, 0.0)).xyz;
        v_normal = vec3_splat(0.0);
        v_color0 = a_color0;
        v_texcoord0 = a_texcoord0;
    } else {
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_color0 = a_color0;
    v_texcoord0 = a_texcoord0;
    v_worldPosition=mul(u_model[0],vec4(a_position,1.0)).xyz;
    v_normal=mul(u_skinWorldNormal,vec4(0.0,0.0,1.0,0.0)).xyz;
    }
}
