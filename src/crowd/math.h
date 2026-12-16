#pragma once
#include "render_ir/scene.h"
#include <cmath>
namespace dfv::crowd {
using ir::Vec3;
inline Vec3 operator+(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec3 operator-(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Vec3 operator*(Vec3 a,float k){return {a.x*k,a.y*k,a.z*k};}
inline float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec3 cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline Vec3 unit_vector(Vec3 a,Vec3 fallback={0,0,1}){float len=dot(a,a);return len>1e-12f?a*(1/std::sqrt(len)):fallback;}
inline Vec3 limited(Vec3 v,float length){return dot(v,v)>length*length?unit_vector(v)*length:v;}
}
