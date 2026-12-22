// Forward direct lighting, linear factors; texture transfer is explicit.
SAMPLER2D(s_materialNormal, 1);
SAMPLER2D(s_materialMetalRough, 2);
SAMPLER2D(s_materialAO, 3);
SAMPLER2D(s_materialEmissive, 4);
SAMPLER2D(s_sunDepth, 5);
SAMPLER2D(s_environment, 6);
uniform vec4 u_ibl; // intensity, longitude offset, linear HDR, ready atlas base width (0 = raw)
uniform mat4 u_sunVP;
uniform vec4 u_shadowParams; // light index + 1, texel size, bias, radius
uniform vec4 u_shadowCenter;

float sunVisibility(vec3 position, float nl)
{
    float distanceToCamera = length(position - u_shadowCenter.xyz);
    vec3 p = mul(u_sunVP, vec4(position, 1.0)).xyz;
    vec2 uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    // Each point sample stores depth at a texel center. Project the geometric
    // receiver plane there before comparing, independent of shading normals.
    vec3 receiver = vec3(uv, p.z);
    vec3 plane = cross(dFdx(receiver), dFdy(receiver));
    float area = abs(plane.z);
    vec2 gradient = -plane.xy * sign(plane.z) / max(max(area, 0.05 * length(plane.xy)), 1.0e-20);
    float texel = u_shadowParams.y;
    vec2 center = (floor(uv / texel) + 0.5) * texel;
    float depth = p.z - u_shadowParams.z * (2.0 - nl);
    // Quadratic B-spline weights shift continuously across texel boundaries.
    // Filter the nine visibility tests, keeping each depth sample independent.
    vec2 f = fract(uv / texel);
    vec2 lo = 0.5 * (1.0 - f) * (1.0 - f);
    vec2 hi = 0.5 * f * f;
    vec2 mid = 1.0 - lo - hi;
    float visible = 0.0;
    for (int y=-1; y<=1; ++y)
        for (int x=-1; x<=1; ++x)
        {
            vec2 tap = clamp(center + vec2(float(x),float(y))*texel,
                             vec2_splat(0.5*texel), vec2_splat(1.0-0.5*texel));
            float receiverDepth = depth + dot(gradient, tap - uv);
            float wx = x < 0 ? lo.x : (x > 0 ? hi.x : mid.x);
            float wy = y < 0 ? lo.y : (y > 0 ? hi.y : mid.y);
            visible += wx * wy * step(receiverDepth, texture2DLod(s_sunDepth, tap, 0.0).r);
        }
    return distanceToCamera > u_shadowParams.w ? 1.0 : visible;
}
uniform vec4 u_surface; // metallic, roughness, mode, reserved
uniform vec4 u_materialExtras; // normal scale, normal present, toon bands, AO strength
uniform vec4 u_emissive;
uniform vec4 u_ambientCount;
uniform vec4 u_cameraPosition;
uniform vec4 u_displaySettings;
uniform vec4 u_lightPosition[8];
uniform vec4 u_lightDirection[8];
uniform vec4 u_lightColor[8];
uniform vec4 u_lightExtra[8];
vec3 materialLinear(vec3 c)
{ return mix(c/12.92,pow((c+0.055)/1.055,vec3_splat(2.4)),step(vec3_splat(0.04045),c)); }
vec3 materialDisplay(vec3 c)
{ c=max(c,vec3_splat(0.0));return mix(c*12.92,1.055*pow(c,vec3_splat(1.0/2.4))-0.055,step(vec3_splat(0.0031308),c)); }
vec3 materialNormalize(vec3 v,vec3 fallback)
{ float l=dot(v,v);return l>0.00000001?v*inversesqrt(l):fallback; }
vec3 sampleNormal(vec3 inputNormal, vec2 uv, vec3 dp1, vec3 dp2, vec2 dt1, vec2 dt2)
{
    vec3 n=materialNormalize(inputNormal,vec3(0.0,0.0,1.0));

    float determinant=dt1.x*dt2.y-dt1.y*dt2.x;
    float safeDeterminant=abs(determinant)>0.00000001?determinant:1.0;
    vec3 t=(dp1*dt2.y-dp2*dt1.y)/safeDeterminant;
    vec3 b=(dp2*dt1.x-dp1*dt2.x)/safeDeterminant;
    t=materialNormalize(t-n*dot(t,n),vec3(1.0,0.0,0.0));
    b=materialNormalize(b-n*dot(b,n)-t*dot(b,t),cross(n,t));
    vec3 mapped=texture2DLod(s_materialNormal,uv,0.0).xyz*2.0-1.0;
    mapped.xy*=u_materialExtras.x;
    vec3 result=materialNormalize(t*mapped.x+b*mapped.y+n*mapped.z,n);
    return mix(n,result,step(0.5,u_materialExtras.y)*step(0.00000001,abs(determinant)));
}
vec3 environmentRay(vec3 ray)
{
    float angle = atan2(ray.x, -ray.z) + u_ibl.y;
    vec2 uv = vec2(0.5 + angle / 6.28318531, 0.5 - asin(clamp(ray.y,-1.0,1.0)) / 3.14159265);
    vec3 sampleRGB = texture2DLod(s_environment,uv,0.0).rgb;
    return u_ibl.z > 0.5 ? sampleRGB : materialLinear(sampleRGB);
}

// Previous estimator is used only while a derived map is unavailable.
vec3 rawEnvironmentLight(vec3 n, vec3 v, vec3 base, float metal, float rough, bool pbr)
{
    vec3 r=reflect(-v,n);
    vec3 t=normalize(cross(abs(n.y)<0.99?vec3(0,1,0):vec3(1,0,0),n));
    vec3 b=cross(n,t);
    vec3 rt=normalize(cross(abs(r.y)<0.99?vec3(0,1,0):vec3(1,0,0),r));
    vec3 rb=cross(r,rt);
    vec3 diffuse=vec3_splat(0.0), specular=vec3_splat(0.0);
    float weight=0.0;
    float alpha=rough*rough;
    for (int k=0;k<24;++k) {
        float u=(float(k)+0.5)/24.0;
        float phi=float(k)*2.39996323;
        vec2 disk=vec2(cos(phi),sin(phi));
        diffuse+=environmentRay(n*sqrt(1.0-u)+(t*disk.x+b*disk.y)*sqrt(u));
        if (pbr) {
            float ch=sqrt((1.0-u)/(1.0-u+alpha*alpha*u));
            vec3 halfway=r*ch+(rt*disk.x+rb*disk.y)*sqrt(max(0.0,1.0-ch*ch));
            vec3 l=reflect(-r,halfway);
            float w=max(dot(r,l),0.0);
            specular+=environmentRay(l)*w;
            weight+=w;
        }
    }
    diffuse*=base/24.0;
    if (pbr) {
        vec3 f0=mix(vec3_splat(0.04),base,metal);
        float nv=clamp(dot(n,v),0.0,1.0);
        vec3 f=f0+(max(vec3_splat(1.0-rough),f0)-f0)*pow(1.0-nv,5.0);
        diffuse=diffuse*(1.0-metal)*(1.0-f)+specular*f/max(weight,0.0001);
    }
    return diffuse*u_ibl.x;
}

vec2 environmentUv(vec3 ray)
{
    float angle=atan2(ray.x,-ray.z)+u_ibl.y;
    return vec2(fract(0.5+angle/6.28318531),0.5-asin(clamp(ray.y,-1.0,1.0))/3.14159265);
}

// Packed lat-long layers. The one-texel cyclic border interpolates across
// longitude zero without bleeding into the next layer at either pole.
vec3 iblTile(vec2 uv, float level)
{
    float w=u_ibl.w;
    float size=w;
    vec2 origin=vec2(1.0,level*w*0.5);
    if(level>=19.0) {
        size=64.0;
        origin=vec2(1.0,w*3.5);
    } else if(level>=11.0) {
        size=w*0.25;
        float row=floor((level-11.0)*0.25);
        origin=vec2(1.0+(level-11.0-4.0*row)*(size+2.0),w*3.25+row*size*0.5);
    } else if(level>=5.0) {
        size=w*0.5;
        float row=floor((level-5.0)*0.5);
        origin=vec2(1.0+(level-5.0-2.0*row)*(size+2.0),w*2.5+row*size*0.5);
    }
    vec2 pixel=origin+vec2(uv.x*size,clamp(uv.y*size*0.5,0.5,size*0.5-0.5));
    return texture2DLod(s_environment,pixel/vec2(w+8.0,w*3.5+32.0),0.0).rgb;
}

vec3 environmentLight(vec3 n, vec3 v, vec3 base, float metal, float rough, bool pbr)
{
    vec3 result=vec3_splat(0.0);
    if(u_ibl.w<1.0) {
        result=rawEnvironmentLight(n,v,base,metal,rough,pbr);
    } else {
        vec3 diffuse=iblTile(environmentUv(n),19.0)*base;
        if(pbr) {
            vec2 uv=environmentUv(reflect(-v,n));
            float level=clamp(18.0+4.0*log2(rough),0.0,18.0);
            float lo=floor(level);
            vec3 specular=mix(iblTile(uv,lo),iblTile(uv,min(lo+1.0,18.0)),level-lo);
            vec3 f0=mix(vec3_splat(0.04),base,metal);
            float nv=clamp(dot(n,v),0.0,1.0);
            vec3 f=f0+(max(vec3_splat(1.0-rough),f0)-f0)*pow(1.0-nv,5.0);
            diffuse=diffuse*(1.0-metal)*(1.0-f)+specular*f;
        }
        result=diffuse*u_ibl.x;
    }
    return result;
}

vec3 displayLinear(vec3 color)
{
    // Apply exposure to linear lit RGB before display conversion. Leave alpha and Unlit alone.
    color *= u_displaySettings.x;
    if (u_displaySettings.y > 0.5) {
        color = max(color, vec3_splat(0.0));
        color = color / (1.0 + color);
    }
    return color;
}

vec3 shadeSurface(vec3 base,vec2 uv,vec3 position,vec3 geometricNormal)
{
    vec3 dp1=dFdx(position), dp2=dFdy(position);
    vec2 dt1=dFdx(uv), dt2=dFdy(uv);
    vec3 dn1=dFdx(geometricNormal), dn2=dFdy(geometricNormal);
    vec3 n=sampleNormal(geometricNormal,uv,dp1,dp2,dt1,dt2);
    vec3 v=materialNormalize(u_cameraPosition.w>0.5?u_cameraPosition.xyz:u_cameraPosition.xyz-position,n);
    if(u_surface.w>0.5&&dot(n,v)<0.0)n=-n;
    vec4 mr=texture2D(s_materialMetalRough,uv);
    float metallic=clamp(u_surface.x*mr.b,0.0,1.0);
    float roughness=clamp(u_surface.y*mr.g,0.045,1.0);
    float ao=mix(1.0,texture2D(s_materialAO,uv).r,u_materialExtras.w);
    vec3 emission=materialLinear(texture2D(s_materialEmissive,uv).rgb)*u_emissive.rgb;
    float diffuseWeight=(u_surface.z>1.5&&u_surface.z<2.5)?1.0-metallic:1.0;
    vec3 color=u_ambientCount.rgb*base*ao*diffuseWeight+emission;
    // Only the prefiltered PBR path has bounded cost per environment lookup.
    bool filterIbl=u_ibl.x>0.0 && u_ibl.w>=1.0 && u_surface.z>1.5 && u_surface.z<2.5;
    if (!filterIbl && u_ibl.x>0.0)
        color+=environmentLight(n,v,base,metallic,roughness,u_surface.z>1.5 && u_surface.z<2.5)*ao;
    for(int i=0;i<8;++i) {
        if(float(i)>=u_ambientCount.w)break;
        vec3 delta=u_lightPosition[i].xyz-position;
        float distance=length(delta);
        vec3 l=-u_lightDirection[i].xyz;float attenuation=1.0;
        if(u_lightColor[i].w>0.5) {
            l=materialNormalize(delta,-u_lightDirection[i].xyz);
            float x=distance/u_lightPosition[i].w;
            float cutoff=max(0.0,1.0-x*x*x*x);
            attenuation=cutoff*cutoff/max(distance*distance,0.01);
            if(u_lightColor[i].w>1.5) {
                float cone=clamp((dot(-l,u_lightDirection[i].xyz)-u_lightDirection[i].w)
                    /max(u_lightExtra[i].x-u_lightDirection[i].w,0.000001),0.0,1.0);
                attenuation*=cone*cone*(3.0-2.0*cone);
            }
        }
        float nl=max(dot(n,l),0.0);
        if (u_shadowParams.x == float(i+1))
            attenuation *= sunVisibility(position, max(dot(n,l),0.0));
        vec3 radiance=u_lightColor[i].rgb*attenuation;
        if(u_surface.z>2.5) {
            float bands=max(u_materialExtras.z,1.0);
            float quantized=min(floor(nl*bands),bands)/bands;
            color+=base*radiance*quantized;
        } else if(u_surface.z<1.5)color+=base*radiance*nl/3.14159265;
        else if(nl>0.0) {
            vec3 h=materialNormalize(l+v,n);float nv=max(dot(n,v),0.0001);
            float nh=max(dot(n,h),0.0),vh=max(dot(v,h),0.0);
            float a=roughness*roughness,a2=a*a;
            float d=nh*nh*(a2-1.0)+1.0;
            float distribution=a2/max(3.14159265*d*d,0.00000001);
            float k=(roughness+1.0)*(roughness+1.0)/8.0;
            float geometry=(nv/(nv*(1.0-k)+k))*(nl/(nl*(1.0-k)+k));
            vec3 f0=mix(vec3_splat(0.04),base,metallic);
            vec3 fresnel=f0+(1.0-f0)*pow(1.0-vh,5.0);
            vec3 diffuse=(1.0-fresnel)*(1.0-metallic)*base/3.14159265;
            vec3 specular=fresnel*(distribution*geometry/max(4.0*nv*nl,0.0001));
            color+=(diffuse+specular)*radiance*nl;
        }
    }
    vec3 finalColor=displayLinear(color);
    if (filterIbl) {
        vec3 sum=vec3_splat(0.0);
        // Two rotated quartets sample eight distinct rows and columns within the pixel.
        // Reconstruct attributes on this primitive only. Raster coverage, shadows,
        // emission and direct light remain center sampled.
        vec2 offset=vec2(0.4375,0.1875);
        for(int tap=0;tap<8;++tap) {
            if(tap==4) offset=vec2(0.3125,-0.0625);
            vec2 st=uv+dt1*offset.x+dt2*offset.y;
            vec3 ng=geometricNormal+dn1*offset.x+dn2*offset.y;
            vec3 ns=sampleNormal(ng,st,dp1,dp2,dt1,dt2);
            if(u_surface.w>0.5 && dot(ns,v)<0.0) ns=-ns;
            vec4 mrTap=texture2DLod(s_materialMetalRough,st,0.0);
            float m=clamp(u_surface.x*mrTap.b,0.0,1.0);
            float r=clamp(u_surface.y*mrTap.g,0.045,1.0);
            // Resolve in the same bounded display space as the LDR framebuffer.
            // Averaging HDR first lets one subpixel saturate the entire pixel.
            vec3 lit = color + environmentLight(ns, v, base, m, r, true) * ao;
            sum += materialDisplay(saturate(displayLinear(lit)));
            offset=vec2(-offset.y,offset.x);
        }
        // The fragment entry point still expects linear RGB.
        finalColor=materialLinear(sum*0.125);
    }
    return finalColor;
}
