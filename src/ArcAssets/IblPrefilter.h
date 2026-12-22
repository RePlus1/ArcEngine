#pragma once
// Private derived texture shared by the asset worker and the renderer.
// Keep the tile layout and roughness schedule in sync with lighting.sh.
#include <algorithm>
#include <bit>
#include <utility>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <stdexcept>
#include <vector>
#include <glm/gtc/packing.hpp>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace Arc::Assets::Ibl {
inline constexpr unsigned version=1, defaultWidth=512;
constexpr unsigned atlasWidth(unsigned w) { return w+8; }
constexpr unsigned atlasHeight(unsigned w) { return 7*w/2+32; }
struct Tile { unsigned x,y,width; };
constexpr Tile tile(unsigned w,unsigned i)
{
    // One cyclic gutter on each side. Clamp latitude within the tile.
    if(i<5) return {1,i*w/2,w};
    if(i<11) return {1+(i-5)%2*(w/2+2),5*w/2+(i-5)/2*(w/4),w/2};
    if(i<19) return {1+(i-11)%4*(w/4+2),13*w/4+(i-11)/4*(w/8),w/4};
    return {1,7*w/2,64};
}
namespace detail {
constexpr double pi=std::numbers::pi;
struct alignas(16) Sum {
    float r=0,g=0,b=0,w=0;
    Sum operator*(float k) const { return {r*k,g*k,b*k,w*k}; }
    Sum operator+(Sum v) const { return {r+v.r,g+v.g,b+v.b,w+v.w}; }
};
using Grid=std::vector<Sum>;

// Contiguous RGB and normalizer spans, split at the wrap point by band().
inline void addSpan(Sum* dst,const Sum* src,unsigned count,float weight)
{
#if defined(__SSE2__) || defined(_M_X64)
    const auto w=_mm_set1_ps(weight);
    for(unsigned i=0;i<count;++i) {
        const auto v=_mm_mul_ps(_mm_load_ps(&src[i].r),w);
        _mm_store_ps(&dst[i].r,_mm_add_ps(_mm_load_ps(&dst[i].r),v));
    }
#else
    for(unsigned i=0;i<count;++i) dst[i]=dst[i]+src[i]*weight;
#endif
}
inline double area(double y0,double y1)
{
    return std::cos(y0*pi)-std::cos(y1*pi);
}

// Separable resampling. Upsample bilinearly; integrate every covered source
// texel on reduction, including fractional rows and the two polar caps.
inline Grid resample(std::span<const float> src,unsigned w,unsigned h,unsigned n)
{
    Grid rows(n*h),out(n*n/2);
    for(unsigned y=0;y<h;++y) for(unsigned x=0;x<n;++x) {
        auto read=[&](unsigned i) {
            auto p=src.data()+4*(y*w+i);
            return Sum{p[0],p[1],p[2],1};
        };
        const double left=double(x)*w/n,right=double(x+1)*w/n;
        auto& value=rows[y*n+x];
        if(w<=n) {
            const double mid=(left+right-1)*.5+w;
            unsigned i=unsigned(mid);
            float t=float(mid-i);
            value=read(i%w)*(1-t)+read((i+1)%w)*t;
        } else for(unsigned i=unsigned(left);i<right;++i)
            value=value+read(i)*float((std::min(right,i+1.)-std::max(left,double(i)))/(right-left));
    }
    for(unsigned y=0;y<n/2;++y) {
        const double top=double(y)*2*h/n,bottom=double(y+1)*2*h/n;
        const double mid=std::clamp((top+bottom-1)*.5,0.,double(h-1));
        const unsigned j=unsigned(mid);
        for(unsigned x=0;x<n;++x) {
            auto& value=out[y*n+x];
            if(h<=n/2) {
                const float t=float(mid-j);
                value=rows[j*n+x]*(1-t)+rows[std::min(j+1,h-1)*n+x]*t;
            } else for(unsigned i=unsigned(top);i<bottom;++i)
                value=value+rows[i*n+x]*float(area(std::max(top,double(i))/h,std::min(bottom,i+1.)/h)/area(top/h,bottom/h));
        }
    }
    return out;
}
inline Grid reduce(const Grid& image,unsigned n)
{
    Grid result(n*n/2);
    for(unsigned y=0;y<n/2;++y) {
        float f=float(area(2.*y/n,(2.*y+1)/n)/area(2.*y/n,(2.*y+2)/n));
        for(unsigned x=0;x<n;++x) {
            const auto* p=&image[4*y*n+2*x];
            result[y*n+x]=(p[0]+p[1])*(.5F*f)+(p[n*2]+p[n*2+1])*(.5F*(1-f));
        }
    }
    return result;
}
inline void expand(const Grid& low,Grid& high,unsigned n)
{
    const unsigned w=n/2;
    for(unsigned y=0;y<n/2;++y) {
        const unsigned y1=y/2,y2=(y%2)?std::min(y1+1,w/2-1):(y1?y1-1:0);
        for(unsigned x=0;x<n;++x) {
            const unsigned a=x/2,b=(a+((x%2)?1:w-1))%w;
            auto row=[&](unsigned j){return low[j*w+a]*.75F+low[j*w+b]*.25F;};
            auto& v=high[y*n+x];
            v=v+row(y1)*.75F+row(y2)*.25F;
        }
    }
}

// Smooth partition of unity in angular distance. Evaluate narrow lobes on
// the finest grid and broad tails on successively coarser solid-angle grids.
// Every input cell contributes, regardless of intensity. Reuse the same
// longitude stencil for the entire output parallel.
inline Grid band(const Grid& image,unsigned n,unsigned finest,double alpha)
{
    Grid result(n*n/2);
    const double step=2*pi/n, a=alpha*alpha;
    auto window=[](double d) {
        double t=std::clamp(2.-d/4.,0.,1.);
        return t*t*(3.-2.*t);
    };
    const double cutoff=n==64?0.:std::cos(8*step);
    if(n!=64 && alpha>=8*step) return result;
    std::vector<double> cosines(n/2+1);
    for(unsigned k=0;k<=n/2;++k) cosines[k]=std::cos(step*k);
    const unsigned reachRows=n==64?16:8;
    for(unsigned y=0;y<n/2;++y) {
        const double theta=(y+.5)*step;
        auto* dst=result.data()+y*n;
        for(unsigned j=y>reachRows?y-reachRows:0;j<std::min(n/2,y+reachRows+1);++j) {
            const double phi=(j+.5)*step;
            const double base=std::cos(theta)*std::cos(phi),scale=std::sin(theta)*std::sin(phi);
            const double solidAngle=area(2.*j/n,2.*(j+1)/n)*step;
            const Sum* src=image.data()+j*n;
            for(unsigned k=0;k<=n/2;++k) {
                const double z=std::min(1.,base+scale*cosines[k]);
                if(z<=0 || z<cutoff) break;
                const double d=std::max(alpha,std::acos(z))/step;
                const double blend=(n==64?1.:window(d))-(n==finest?0.:window(2*d));
                if(blend<=0) continue;
                const double denom=(1-z)+a*(1+z);
                const float weight=float(solidAngle*blend*z/(denom*denom));
                auto accumulate=[&](unsigned offset) {
                    addSpan(dst,src+offset,n-offset,weight);
                    addSpan(dst+n-offset,src,offset,weight);
                };
                accumulate(k);
                if(k && k<n/2) accumulate(n-k);
            }
        }
    }
    return result;
}
} // namespace detail

inline std::vector<std::uint16_t> build(unsigned width,unsigned height,
    std::span<const float> rgba,unsigned w=defaultWidth)
{
    if(!width || !height || width>16384 || height>16384 || rgba.size()!=4ull*width*height ||
       (w!=512 && w!=1024)) throw std::invalid_argument("IBL_SOURCE_SIZE");
    for(float v:rgba) if(!(v>=0 && v<=65504)) throw std::invalid_argument("IBL_SOURCE_RANGE");
    const unsigned stride=atlasWidth(w);
    std::vector<std::uint16_t> atlas(stride*atlasHeight(w)*4);
    // Normalized kernels reproduce a constant field exactly at every roughness.
    if(std::equal(rgba.begin()+4,rgba.end(),rgba.begin())) {
        const std::uint16_t color[]={glm::packHalf1x16(rgba[0]),glm::packHalf1x16(rgba[1]),
                                    glm::packHalf1x16(rgba[2]),glm::packHalf1x16(1.F)};
        for(std::size_t i=0;i<atlas.size();i+=4) std::copy_n(color,4,atlas.data()+i);
        return atlas;
    }
    std::vector<detail::Grid> pyramid;
    pyramid.push_back(detail::resample(rgba,width,height,w));
    for(unsigned n=w/2;n>=64;n/=2) pyramid.push_back(detail::reduce(pyramid.back(),n));
    for(unsigned i=0;i<=19;++i) {
        const Tile dest=tile(w,i);
        // alpha=1 reduces the normalized GGX kernel to cosine / pi.
        const double alpha=i==19?1.:std::exp2((double(i)-18)*.5);
        detail::Grid sum;
        for(unsigned n=64;n<=dest.width;n*=2) {
            const auto level=pyramid.size()-1-std::size_t(std::countr_zero(n/64));
            auto finer=detail::band(pyramid[level],n,dest.width,alpha);
            if(!sum.empty()) detail::expand(sum,finer,n);
            sum=std::move(finer);
        }
        for(unsigned y=0;y<dest.width/2;++y) for(unsigned x=0;x<dest.width+2;++x) {
            const auto v=sum[y*dest.width+(x+dest.width-1)%dest.width];
            auto* out=atlas.data()+4*((dest.y+y)*stride+dest.x-1+x);
            out[0]=glm::packHalf1x16(v.r/v.w);
            out[1]=glm::packHalf1x16(v.g/v.w);
            out[2]=glm::packHalf1x16(v.b/v.w);
            out[3]=glm::packHalf1x16(1.F);
        }
    }
    return atlas;
}
}
