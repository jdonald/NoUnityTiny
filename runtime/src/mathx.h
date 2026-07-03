// Minimal math library, Unity conventions: left-handed world (+x right,
// +y up, +z forward), quaternions xyzw, column-major mat4 (m[col*4+row]),
// vectors transformed as M*v. View space flips z (camera looks down -z),
// matching Unity's view matrix, so standard GL projection applies.
#pragma once
#include <cmath>
#include <cstring>

struct vec2 { float x=0, y=0; };
struct vec3 {
    float x=0, y=0, z=0;
    vec3() {} vec3(float a,float b,float c):x(a),y(b),z(c) {}
    vec3 operator+(const vec3& o) const { return {x+o.x, y+o.y, z+o.z}; }
    vec3 operator-(const vec3& o) const { return {x-o.x, y-o.y, z-o.z}; }
    vec3 operator*(float s) const { return {x*s, y*s, z*s}; }
    vec3 operator*(const vec3& o) const { return {x*o.x, y*o.y, z*o.z}; }
    vec3 operator-() const { return {-x,-y,-z}; }
    vec3& operator+=(const vec3& o){ x+=o.x; y+=o.y; z+=o.z; return *this; }
};
struct vec4 {
    float x=0, y=0, z=0, w=0;
    vec4() {} vec4(float a,float b,float c,float d):x(a),y(b),z(c),w(d) {}
    vec4(const vec3& v, float d):x(v.x),y(v.y),z(v.z),w(d) {}
};
inline float dot(const vec3&a, const vec3&b){ return a.x*b.x+a.y*b.y+a.z*b.z; }
inline vec3 cross(const vec3&a, const vec3&b){ return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline float length(const vec3&v){ return std::sqrt(dot(v,v)); }
inline vec3 normalize(const vec3&v){ float l=length(v); return l>1e-12f? v*(1.f/l): vec3{0,0,1}; }
inline vec3 lerp(const vec3&a,const vec3&b,float t){ return a+(b-a)*t; }

struct quat {
    float x=0, y=0, z=0, w=1;
    quat() {} quat(float a,float b,float c,float d):x(a),y(b),z(c),w(d) {}
};
inline quat qmul(const quat&a, const quat&b){
    return { a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
             a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
             a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w,
             a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z };
}
inline quat qnormalize(const quat&q){
    float l = std::sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
    if (l < 1e-12f) return {0,0,0,1};
    return {q.x/l, q.y/l, q.z/l, q.w/l};
}
inline quat qaxis(const vec3& axis, float rad){
    float s = std::sin(rad*0.5f);
    return qnormalize({axis.x*s, axis.y*s, axis.z*s, std::cos(rad*0.5f)});
}
inline quat qeuler(float xDeg, float yDeg, float zDeg){
    // Unity order: Z then X then Y (q = qy * qx * qz)
    const float d2r = 3.14159265358979f/180.f;
    quat qx = qaxis({1,0,0}, xDeg*d2r), qy = qaxis({0,1,0}, yDeg*d2r), qz = qaxis({0,0,1}, zDeg*d2r);
    return qmul(qy, qmul(qx, qz));
}
inline vec3 qrot(const quat&q, const vec3&v){
    vec3 u{q.x,q.y,q.z};
    return u*(2.f*dot(u,v)) + v*(q.w*q.w - dot(u,u)) + cross(u,v)*(2.f*q.w);
}
inline quat qslerp(quat a, const quat& b, float t){
    float d = a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;
    if (d < 0){ a = {-a.x,-a.y,-a.z,-a.w}; d = -d; }
    if (d > 0.9995f){
        return qnormalize({a.x+(b.x-a.x)*t, a.y+(b.y-a.y)*t, a.z+(b.z-a.z)*t, a.w+(b.w-a.w)*t});
    }
    float th = std::acos(d), s = std::sin(th);
    float wa = std::sin((1-t)*th)/s, wb = std::sin(t*th)/s;
    return {a.x*wa+b.x*wb, a.y*wa+b.y*wb, a.z*wa+b.z*wb, a.w*wa+b.w*wb};
}

struct mat4 {
    float m[16]; // column major
    mat4(){ identity(); }
    void identity(){ std::memset(m,0,sizeof m); m[0]=m[5]=m[10]=m[15]=1; }
    float& at(int r,int c){ return m[c*4+r]; }
    float at(int r,int c) const { return m[c*4+r]; }
};
inline mat4 mmul(const mat4&a, const mat4&b){
    mat4 r;
    for (int c=0;c<4;c++) for (int row=0;row<4;row++){
        float s=0; for (int k=0;k<4;k++) s += a.m[k*4+row]*b.m[c*4+k];
        r.m[c*4+row]=s;
    }
    return r;
}
inline vec4 mmulv(const mat4&a, const vec4&v){
    vec4 r;
    r.x = a.m[0]*v.x + a.m[4]*v.y + a.m[8]*v.z  + a.m[12]*v.w;
    r.y = a.m[1]*v.x + a.m[5]*v.y + a.m[9]*v.z  + a.m[13]*v.w;
    r.z = a.m[2]*v.x + a.m[6]*v.y + a.m[10]*v.z + a.m[14]*v.w;
    r.w = a.m[3]*v.x + a.m[7]*v.y + a.m[11]*v.z + a.m[15]*v.w;
    return r;
}
inline vec3 mpoint(const mat4&a, const vec3&v){ vec4 r=mmulv(a,{v,1}); return {r.x,r.y,r.z}; }
inline vec3 mvector(const mat4&a, const vec3&v){ vec4 r=mmulv(a,{v,0}); return {r.x,r.y,r.z}; }
inline mat4 mtrs(const vec3&t, const quat&q, const vec3&s){
    mat4 r;
    float x=q.x,y=q.y,z=q.z,w=q.w;
    float xx=x*x, yy=y*y, zz=z*z, xy=x*y, xz=x*z, yz=y*z, wx=w*x, wy=w*y, wz=w*z;
    r.m[0]=(1-2*(yy+zz))*s.x; r.m[1]=(2*(xy+wz))*s.x;   r.m[2]=(2*(xz-wy))*s.x;   r.m[3]=0;
    r.m[4]=(2*(xy-wz))*s.y;   r.m[5]=(1-2*(xx+zz))*s.y; r.m[6]=(2*(yz+wx))*s.y;   r.m[7]=0;
    r.m[8]=(2*(xz+wy))*s.z;   r.m[9]=(2*(yz-wx))*s.z;   r.m[10]=(1-2*(xx+yy))*s.z; r.m[11]=0;
    r.m[12]=t.x; r.m[13]=t.y; r.m[14]=t.z; r.m[15]=1;
    return r;
}
inline mat4 minverse(const mat4& a){
    // general 4x4 inverse (Cramer); scenes use affine but text/UI may not
    const float* s = a.m;
    float inv[16];
    inv[0]=s[5]*s[10]*s[15]-s[5]*s[11]*s[14]-s[9]*s[6]*s[15]+s[9]*s[7]*s[14]+s[13]*s[6]*s[11]-s[13]*s[7]*s[10];
    inv[4]=-s[4]*s[10]*s[15]+s[4]*s[11]*s[14]+s[8]*s[6]*s[15]-s[8]*s[7]*s[14]-s[12]*s[6]*s[11]+s[12]*s[7]*s[10];
    inv[8]=s[4]*s[9]*s[15]-s[4]*s[11]*s[13]-s[8]*s[5]*s[15]+s[8]*s[7]*s[13]+s[12]*s[5]*s[11]-s[12]*s[7]*s[9];
    inv[12]=-s[4]*s[9]*s[14]+s[4]*s[10]*s[13]+s[8]*s[5]*s[14]-s[8]*s[6]*s[13]-s[12]*s[5]*s[10]+s[12]*s[6]*s[9];
    inv[1]=-s[1]*s[10]*s[15]+s[1]*s[11]*s[14]+s[9]*s[2]*s[15]-s[9]*s[3]*s[14]-s[13]*s[2]*s[11]+s[13]*s[3]*s[10];
    inv[5]=s[0]*s[10]*s[15]-s[0]*s[11]*s[14]-s[8]*s[2]*s[15]+s[8]*s[3]*s[14]+s[12]*s[2]*s[11]-s[12]*s[3]*s[10];
    inv[9]=-s[0]*s[9]*s[15]+s[0]*s[11]*s[13]+s[8]*s[1]*s[15]-s[8]*s[3]*s[13]-s[12]*s[1]*s[11]+s[12]*s[3]*s[9];
    inv[13]=s[0]*s[9]*s[14]-s[0]*s[10]*s[13]-s[8]*s[1]*s[14]+s[8]*s[2]*s[13]+s[12]*s[1]*s[10]-s[12]*s[2]*s[9];
    inv[2]=s[1]*s[6]*s[15]-s[1]*s[7]*s[14]-s[5]*s[2]*s[15]+s[5]*s[3]*s[14]+s[13]*s[2]*s[7]-s[13]*s[3]*s[6];
    inv[6]=-s[0]*s[6]*s[15]+s[0]*s[7]*s[14]+s[4]*s[2]*s[15]-s[4]*s[3]*s[14]-s[12]*s[2]*s[7]+s[12]*s[3]*s[6];
    inv[10]=s[0]*s[5]*s[15]-s[0]*s[7]*s[13]-s[4]*s[1]*s[15]+s[4]*s[3]*s[13]+s[12]*s[1]*s[7]-s[12]*s[3]*s[5];
    inv[14]=-s[0]*s[5]*s[14]+s[0]*s[6]*s[13]+s[4]*s[1]*s[14]-s[4]*s[2]*s[13]-s[12]*s[1]*s[6]+s[12]*s[2]*s[5];
    inv[3]=-s[1]*s[6]*s[11]+s[1]*s[7]*s[10]+s[5]*s[2]*s[11]-s[5]*s[3]*s[10]-s[9]*s[2]*s[7]+s[9]*s[3]*s[6];
    inv[7]=s[0]*s[6]*s[11]-s[0]*s[7]*s[10]-s[4]*s[2]*s[11]+s[4]*s[3]*s[10]+s[8]*s[2]*s[7]-s[8]*s[3]*s[6];
    inv[11]=-s[0]*s[5]*s[11]+s[0]*s[7]*s[9]+s[4]*s[1]*s[11]-s[4]*s[3]*s[9]-s[8]*s[1]*s[7]+s[8]*s[3]*s[5];
    inv[15]=s[0]*s[5]*s[10]-s[0]*s[6]*s[9]-s[4]*s[1]*s[10]+s[4]*s[2]*s[9]+s[8]*s[1]*s[6]-s[8]*s[2]*s[5];
    float det = s[0]*inv[0]+s[1]*inv[4]+s[2]*inv[8]+s[3]*inv[12];
    mat4 r;
    if (std::fabs(det) < 1e-20f){ r.identity(); return r; }
    det = 1.f/det;
    for (int i=0;i<16;i++) r.m[i] = inv[i]*det;
    return r;
}
inline mat4 mperspective(float fovyDeg, float aspect, float zn, float zf){
    mat4 r; std::memset(r.m,0,sizeof r.m);
    float f = 1.f/std::tan(fovyDeg*3.14159265f/360.f);
    r.m[0]=f/aspect; r.m[5]=f;
    r.m[10]=(zf+zn)/(zn-zf); r.m[11]=-1;
    r.m[14]=2*zf*zn/(zn-zf);
    return r;
}
inline mat4 mortho(float l,float r_,float b,float t,float zn,float zf){
    mat4 r; std::memset(r.m,0,sizeof r.m);
    r.m[0]=2/(r_-l); r.m[5]=2/(t-b); r.m[10]=-2/(zf-zn);
    r.m[12]=-(r_+l)/(r_-l); r.m[13]=-(t+b)/(t-b); r.m[14]=-(zf+zn)/(zf-zn); r.m[15]=1;
    return r;
}
// view matrix: world-to-camera with z flipped (Unity convention)
inline mat4 mview(const mat4& camWorld){
    mat4 inv = minverse(camWorld);
    for (int c=0;c<4;c++) inv.m[c*4+2] = -inv.m[c*4+2];
    return inv;
}
inline float clampf(float v,float a,float b){ return v<a?a:(v>b?b:v); }
inline float saturate(float v){ return clampf(v,0,1); }
