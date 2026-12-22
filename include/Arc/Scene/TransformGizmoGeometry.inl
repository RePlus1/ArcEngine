#pragma once

namespace Arc::Scene
{
// All points are world space. Rendering and new part picking consume this same mesh.
struct GizmoTriangle final {
    glm::vec3 a, b, c;
    GizmoPart part = GizmoPart::None;
    int colorAxis = -1; // -1: centre white, -2: drag feedback yellow
    float opacity = 1;
    bool shaded = false;
};
struct GizmoGeometryOptions final {
    std::optional<bool> local;
    std::optional<float> orthographicHeight;
    // Orthographic callers supply camera backward, independent of eye distance.
    std::optional<glm::vec3> towardCamera;
    GizmoPart activePart = GizmoPart::None;
    std::optional<glm::vec3> dragStartDir; // World-space direction, projected onto the rotation plane.
    std::optional<float> dragAngleRad;   // Signed, unwrapped radians around the active world axis.
};
[[nodiscard]] inline std::array<int,2> gizmoPartAxes(GizmoPart part) {
    switch(part) {
    case GizmoPart::AxisX:return {0,-1}; case GizmoPart::AxisY:return {1,-1}; case GizmoPart::AxisZ:return {2,-1};
    case GizmoPart::PlaneXY:return {0,1}; case GizmoPart::PlaneYZ:return {1,2}; case GizmoPart::PlaneXZ:return {0,2};
    default:return {-1,-1};
    }
}
namespace GizmoGeometryDetail {
inline constexpr float pi=3.14159265358979323846F;
inline bool finite(glm::vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
struct Mesh {
    std::vector<GizmoTriangle> triangles;
    GizmoPart part=GizmoPart::None;
    int color=-1;float opacity=1;bool shaded=false;
    void triangle(glm::vec3 a,glm::vec3 b,glm::vec3 c) {
        const auto area=glm::cross(b-a,c-a);
        if(finite(a)&&finite(b)&&finite(c)&&glm::dot(area,area)>0)
            triangles.push_back({a,b,c,part,color,opacity,shaded});
    }
    void quad(glm::vec3 a,glm::vec3 b,glm::vec3 c,glm::vec3 d){triangle(a,b,c);triangle(a,c,d);}
    void band(glm::vec3 a,glm::vec3 b,glm::vec3 normal,float halfWidth) {
        auto side=glm::cross(normal,b-a);const float size=glm::length(side);
        if(size<=0)return;side*=halfWidth/size;quad(a-side,b-side,b+side,a+side);
    }
    void box(glm::vec3 c,const std::array<glm::vec3,3>& axes,float half) {
        const auto x=axes[0]*half,y=axes[1]*half,z=axes[2]*half;
        quad(c-x-y-z,c-x+y-z,c+x+y-z,c+x-y-z);quad(c-x-y+z,c+x-y+z,c+x+y+z,c-x+y+z);
        quad(c-x-y-z,c+x-y-z,c+x-y+z,c-x-y+z);quad(c-x+y-z,c-x+y+z,c+x+y+z,c+x+y-z);
        quad(c-x-y-z,c-x-y+z,c-x+y+z,c-x+y-z);quad(c+x-y-z,c+x+y-z,c+x+y+z,c+x-y+z);
    }
    void cylinder(glm::vec3 a,glm::vec3 b,float ra,float rb) {
        const auto axis=glm::normalize(b-a);
        auto u=glm::normalize(glm::cross(axis,std::abs(axis.y)<.9F?glm::vec3(0,1,0):glm::vec3(1,0,0)));
        auto v=glm::cross(axis,u);
        for(int j=0;j<12;++j) {
            const float p=2*pi*j/12,q=2*pi*(j+1)/12;
            const auto d=u*std::cos(p)+v*std::sin(p),e=u*std::cos(q)+v*std::sin(q);
            quad(a+d*ra,a+e*ra,b+e*rb,b+d*rb);
            if(ra>0)triangle(a,a+e*ra,a+d*ra);
            if(rb>0)triangle(b,b+d*rb,b+e*rb);
        }
    }
    void sphere(glm::vec3 c,float radius) {
        const auto point=[&](int row,int col){const float p=pi*row/6,q=2*pi*col/12;return c+radius*glm::vec3(std::sin(p)*std::cos(q),std::cos(p),std::sin(p)*std::sin(q));};
        for(int row=0;row<6;++row)for(int col=0;col<12;++col)quad(point(row,col),point(row,col+1),point(row+1,col+1),point(row+1,col));
    }
};
}

[[nodiscard]] inline std::vector<GizmoTriangle> buildTransformGizmoGeometry(
    const glm::mat4& world,glm::vec3 eye,int tool,const GizmoGeometryOptions& options={})
{
    using namespace GizmoGeometryDetail;
    Mesh mesh;
    if(tool<0||tool>2||!finite(eye))return {};
    for(int c=0;c<4;++c)for(int r=0;r<4;++r)if(!std::isfinite(world[c][r]))return {};
    const glm::vec3 origin(world[3]);const float length=gizmoLength(origin,eye,options.orthographicHeight);
    if(!std::isfinite(length)||length<=0)return {};
    auto toward=options.towardCamera.value_or(eye-origin);
    if(!finite(toward))return {};
    std::array<glm::vec3,3> axes;
    for(int i=0;i<3;++i)axes[i]=gizmoDirection(world,i,tool,options.local);
    mesh.triangles.reserve(1200);
    for(int axis=0;axis<3;++axis) {
        mesh.part=static_cast<GizmoPart>(axis);mesh.color=axis;mesh.shaded=true;
        if(tool!=1) {
            mesh.cylinder(origin+axes[axis]*length*.12F,origin+axes[axis]*length*(tool==0?.78F:.94F),length*.018F,length*.018F);
            if(tool==0)mesh.cylinder(origin+axes[axis]*length*.76F,origin+axes[axis]*length,length*.10F,0);
            else mesh.box(origin+axes[axis]*length*.975F,axes,length*.065F);
            continue;
        }
        mesh.shaded=false;
        const auto normal=axes[axis];
        auto u=axes[(axis+1)%3]-normal*glm::dot(normal,axes[(axis+1)%3]);
        if(glm::length(u)<1e-6F)continue;
        u=glm::normalize(u);auto v=glm::normalize(glm::cross(normal,u));
        if(glm::dot(toward,u)<0)u=-u;if(glm::dot(toward,v)<0)v=-v;
        const bool active=options.activePart==mesh.part;
        const int steps=active?96:24;const float sweep=active?2*pi:pi*.5F;
        for(int j=0;j<steps;++j) {
            const float a=sweep*j/steps,b=sweep*(j+1)/steps;
            const auto p=u*std::cos(a)+v*std::sin(a),q=u*std::cos(b)+v*std::sin(b);
            mesh.quad(origin+p*length*.825F,origin+q*length*.825F,origin+q*length*.875F,origin+p*length*.875F);
        }
        if(!active)continue;
        for(int tick=0;tick<24;++tick) {
            const float a=tick*pi/12;const auto p=u*std::cos(a)+v*std::sin(a);
            mesh.band(origin+p*length*(tick%3==0?.72F:.77F),origin+p*length*.82F,normal,length*.006F);
        }
        if(!options.dragStartDir||!options.dragAngleRad||!finite(*options.dragStartDir)||!std::isfinite(*options.dragAngleRad))continue;
        auto start=*options.dragStartDir-normal*glm::dot(normal,*options.dragStartDir);
        if(glm::length(start)<1e-6F)continue;start=glm::normalize(start);
        const auto tangent=glm::cross(normal,start);
        const float angle=std::remainder(*options.dragAngleRad,2*pi);
        const auto current=start*std::cos(angle)+tangent*std::sin(angle);
        mesh.color=-2;
        const float fan=std::clamp(*options.dragAngleRad,-2*pi,2*pi);
        const int count=std::max(1,static_cast<int>(std::ceil(std::abs(fan)*96/(2*pi))));
        mesh.opacity=.32F;
        for(int j=0;j<count;++j) {
            const float a=fan*j/count,b=fan*(j+1)/count;
            mesh.triangle(origin,origin+(start*std::cos(a)+tangent*std::sin(a))*length*.81F,
                origin+(start*std::cos(b)+tangent*std::sin(b))*length*.81F);
        }
        mesh.opacity=1;
        mesh.band(origin,origin+start*length*.85F,normal,length*.009F);
        mesh.band(origin,origin+current*length*.85F,normal,length*.012F);
    }
    if(tool==1)return mesh.triangles;
    mesh.shaded=false;
    for(auto part:{GizmoPart::PlaneXY,GizmoPart::PlaneYZ,GizmoPart::PlaneXZ}) {
        mesh.part=part;const auto pair=gizmoPartAxes(part);const auto u=axes[pair[0]],v=axes[pair[1]];
        const auto normal=glm::cross(u,v);if(glm::length(normal)<1e-6F)continue;
        mesh.color=3-pair[0]-pair[1];
        if(tool==0) {
            const auto a=origin+(u+v)*length*.24F,b=origin+(u*.42F+v*.24F)*length;
            const auto c=origin+(u+v)*length*.42F,d=origin+(u*.24F+v*.42F)*length;
            mesh.opacity=.28F;mesh.quad(a,b,c,d);mesh.opacity=1;
            mesh.color=pair[0];mesh.band(b,c,normal,length*.008F);
            mesh.color=pair[1];mesh.band(d,c,normal,length*.008F);
        } else {
            mesh.band(origin+u*length*.55F,origin+v*length*.55F,normal,length*.018F);
        }
    }
    mesh.part=GizmoPart::Center;mesh.color=-1;mesh.shaded=true;
    if(tool==0)mesh.sphere(origin,length*.075F);else mesh.box(origin,axes,length*.07F);
    return mesh.triangles;
}

// Legacy 2D axes remain world X/Y. XY fill occupies the same 24%-42% square as 3D.
[[nodiscard]] inline std::vector<GizmoTriangle> buildMoveGizmo2DGeometry(glm::vec3 origin,float length) {
    using namespace GizmoGeometryDetail;Mesh mesh;
    if(!finite(origin)||!std::isfinite(length)||length<=0)return {};
    const glm::vec3 x(1,0,0),y(0,1,0),z(0,0,1);
    for(int axis=0;axis<2;++axis) {
        mesh.part=static_cast<GizmoPart>(axis);mesh.color=axis;
        const auto u=axis==0?x:y,v=axis==0?y:x;
        mesh.band(origin+u*length*.10F,origin+u*length*.78F,z,length*.025F);
        mesh.triangle(origin+u*length,origin+(u*.74F+v*.10F)*length,origin+(u*.74F-v*.10F)*length);
    }
    mesh.part=GizmoPart::PlaneXY;mesh.color=2;mesh.opacity=.28F;
    const auto a=origin+(x+y)*length*.24F,b=origin+(x*.42F+y*.24F)*length,c=origin+(x+y)*length*.42F,d=origin+(x*.24F+y*.42F)*length;
    mesh.quad(a,b,c,d);mesh.opacity=1;mesh.color=0;mesh.band(b,c,z,length*.008F);mesh.color=1;mesh.band(d,c,z,length*.008F);
    mesh.part=GizmoPart::Center;mesh.color=-1;
    mesh.quad(origin-(x+y)*length*.055F,origin+(x-y)*length*.055F,origin+(x+y)*length*.055F,origin+(-x+y)*length*.055F);
    return mesh.triangles;
}

struct GizmoPick final {GizmoPart part=GizmoPart::None;float distance=std::numeric_limits<float>::infinity();};
// Double-sided ray/triangle picking, including the exact translucent fill and solid tips.
// Ray direction need not be normalized; returned distance is measured in world units.
[[nodiscard]] inline GizmoPick pickGizmoGeometry(std::span<const GizmoTriangle> triangles,glm::vec3 origin,glm::vec3 direction) {
    using namespace GizmoGeometryDetail;GizmoPick result;
    const float size=glm::length(direction);
    if(!finite(origin)||!finite(direction)||!std::isfinite(size)||size<=0)return result;
    direction/=size;
    for(const auto& triangle:triangles) {
        const auto e1=triangle.b-triangle.a,e2=triangle.c-triangle.a,p=glm::cross(direction,e2);
        const float det=glm::dot(e1,p),scale=glm::length(e1)*glm::length(e2);
        if(!std::isfinite(det)||std::abs(det)<=scale*1e-7F)continue;
        const auto t=origin-triangle.a;const float u=glm::dot(t,p)/det;
        if(u<0||u>1)continue;const auto q=glm::cross(t,e1);const float v=glm::dot(direction,q)/det;
        if(v<0||u+v>1)continue;const float distance=glm::dot(e2,q)/det;
        // The centre is also drawn last, so it remains usable over a foreshortened axis.
        const bool centre=triangle.part==GizmoPart::Center,previousCentre=result.part==GizmoPart::Center;
        if(std::isfinite(distance)&&distance>=0&&((centre&&!previousCentre)||(centre==previousCentre&&distance<result.distance)))result={triangle.part,distance};
    }
    return result;
}
} // namespace Arc::Scene
