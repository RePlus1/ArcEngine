#pragma once
#include <Arc/Scene/Components.h>
#include <optional>
#include <string>

namespace Arc::Physics {
struct RoundCollider2DGeometry {glm::vec2 centre{0},point1{0},point2{0};float radius=0;bool operator==(const RoundCollider2DGeometry&)const=default;};
// Exact native circles/capsules require an XY similarity transform, including reflections.
[[nodiscard]] inline std::optional<RoundCollider2DGeometry> roundCollider2DGeometry(
    const Scene::BoxCollider2DComponent& c,const glm::mat4& matrix,std::string& error)
{
    const auto fail=[&](const char* message)->std::optional<RoundCollider2DGeometry>{error=message;return {};};
    if(!Scene::validBoxCollider2D(c)||c.shape==0)return fail("Invalid round BoxCollider2D configuration");
    for(int col=0;col<4;++col)for(int row=0;row<4;++row)if(!std::isfinite(matrix[col][row]))return fail("Non-finite Box2D shape mapping");
    const glm::vec2 x(matrix[0]),y(matrix[1]);const float sx=glm::length(x),sy=glm::length(y);
    if(sx<=0||sy<=0||std::abs(sx-sy)>1e-5F*std::max(sx,sy)||std::abs(glm::dot(x,y))>1e-5F*sx*sy
        ||std::abs(matrix[0].z)>1e-5F||std::abs(matrix[1].z)>1e-5F)
        return fail("Box2D Circle/Capsule requires equal XY scale without shear or tilt");
    RoundCollider2DGeometry result;result.centre=glm::vec2(matrix*glm::vec4(c.offset,0,1));result.radius=c.radius*sx;
    const float halfHeight=c.shape==2?c.halfHeight:0;
    result.point1=result.centre-y*halfHeight;result.point2=result.centre+y*halfHeight;
    if(!std::isfinite(result.radius)||result.radius<.005F||result.radius>5000||halfHeight*sy>5000)
        return fail("Scaled Box2D Circle/Capsule radius or half height exceeds physics limits");
    if(halfHeight>0&&glm::distance(result.point1,result.point2)<.01F)
        return fail("Box2D capsule segment must be zero or at least 0.01 metres after scaling");
    error.clear();return result;
}
}
