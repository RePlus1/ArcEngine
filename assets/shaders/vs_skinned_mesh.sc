$input a_position, a_normal, a_texcoord0, a_indices, a_weight
$output v_texcoord0, v_normal, v_worldPosition
#include <bgfx_shader.sh>
uniform mat4 u_skinMatrices[64];
uniform mat4 u_skinNormals[64];
uniform mat4 u_skinWorldNormal;
void main()
{
    vec4 p = mul(u_skinMatrices[int(a_indices.x)], vec4(a_position, 1.0)) * a_weight.x
           + mul(u_skinMatrices[int(a_indices.y)], vec4(a_position, 1.0)) * a_weight.y
           + mul(u_skinMatrices[int(a_indices.z)], vec4(a_position, 1.0)) * a_weight.z
           + mul(u_skinMatrices[int(a_indices.w)], vec4(a_position, 1.0)) * a_weight.w;
    vec4 n = mul(u_skinNormals[int(a_indices.x)], vec4(a_normal, 0.0)) * a_weight.x
           + mul(u_skinNormals[int(a_indices.y)], vec4(a_normal, 0.0)) * a_weight.y
           + mul(u_skinNormals[int(a_indices.z)], vec4(a_normal, 0.0)) * a_weight.z
           + mul(u_skinNormals[int(a_indices.w)], vec4(a_normal, 0.0)) * a_weight.w;
    gl_Position = mul(u_modelViewProj, p);
    v_normal = normalize(mul(u_skinWorldNormal, vec4(n.xyz, 0.0)).xyz);
    v_texcoord0 = a_texcoord0;
    v_worldPosition=mul(u_model[0],p).xyz;
}
