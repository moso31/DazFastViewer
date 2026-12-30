"use strict";

const CavityShaders = (() => {
  const geometry = `#version 300 es
    precision highp float;
    precision highp sampler2DArray;
    uniform sampler2DArray uFields;
    uniform vec4 uWeights;
    uniform float uRelief, uPhase, uMotion, uTravel;
    uniform vec2 uLens;
    uniform mat3 uView;
    out vec3 vPosition, vNormal, vTangent;
    out vec4 vSurface;

    const int cols = ${CavityModel.columns};
    const float stepSize = ${CavityModel.step};
    const float start = ${CavityModel.start};
    const float tau = 6.283185307;
    vec2 center(float z) {
      return vec2(0.44 * sin(z * 1.04) + 0.18 * sin(z * 0.56) - 0.07 * sin(z * 2.1),
                  0.21 * sin(z * 1.18) + 0.07 * sin(z * 2.5 - 0.4))
             + vec2(.86,-.28) * smoothstep(5.3,8.3,z);
    }
    vec2 derivative(float z) {
      float t = clamp((z - 5.3)/3.,0.,1.);
      return vec2(0.4576 * cos(z * 1.04) + 0.1008 * cos(z * 0.56) - 0.147 * cos(z * 2.1),
                  0.2478 * cos(z * 1.18) + 0.175 * cos(z * 2.5 - 0.4))
             + vec2(.86,-.28) * 2.*t*(1.-t);
    }
    // 每个顶点都依赖同一个随时间推进的收缩波，黏丝的锚点也用这里的位移。
    vec3 wall(ivec2 index) {
      ivec2 uv = ivec2((index.x + cols) % cols, index.y);
      float a = float(index.x) * stepSize;
      float z = start + float(index.y) * stepSize;
      vec4 base = texelFetch(uFields, ivec3(uv, 0), 0);
      vec4 fold = vec4(0.0);
      if (uWeights.x > 0.) fold += uWeights.x * texelFetch(uFields, ivec3(uv,1), 0);
      if (uWeights.y > 0.) fold += uWeights.y * texelFetch(uFields, ivec3(uv,2), 0);
      if (uWeights.z > 0.) fold += uWeights.z * texelFetch(uFields, ivec3(uv,3), 0);
      if (uWeights.w > 0.) fold += uWeights.w * texelFetch(uFields, ivec3(uv,4), 0);

      float secondary = 3.*a - 1.3*z + uPhase;
      float t = z * 2.4 - uPhase + 0.48 * sin(2.0*a + z) + uWeights.w*.36*sin(secondary);
      float strength = uMotion * (0.036 + 0.04 * fold.x);
      vec3 r = base.xyz - uRelief * fold.xyz + strength * vec3(
        sin(t), cos(t) * 0.96 * cos(2.0*a + z), cos(t) * (2.4 + 0.48 * cos(2.0*a + z)));
      r.yz += uMotion * 0.04 * fold.yz * sin(t);
      r.yz += strength * cos(t) * uWeights.w*.36*cos(secondary)*vec2(3.,-1.3);
      vec2 dir = vec2(cos(a),sin(a));
      vec3 da = vec3(dir * r.y + vec2(-dir.y, dir.x) * r.x, 0.0);
      vec3 dz = vec3(derivative(z) + dir * r.z, 1.0);
      vNormal = normalize(cross(dz, da));
      vTangent = normalize(da);
      vSurface = vec4(a/tau, z/tau, base.w - uRelief * fold.w, uRelief * fold.x);
      return vec3(center(z) + dir * r.x, z);
    }
    void project(vec3 world) {
      vPosition = world - vec3(center(uTravel) - vec2(0.055,0.032), uTravel);
      vec3 p = vPosition * uView;
      gl_PointSize = 1.;
      gl_Position = vec4(p.xy * uLens, 1.00286 * p.z - 0.02003, p.z);
    }
  `;

  const wallVertex = geometry + `
    void main() {
      project(wall(ivec2(gl_VertexID % (cols+1), gl_VertexID / (cols+1))));
    }
  `;

  const threadVertex = geometry + `
    layout(location=0) in vec4 endpoints;
    layout(location=1) in vec2 sizeSeed;
    void main() {
      vec3 p = wall(ivec2(endpoints.xy));
      p -= vNormal * sizeSeed.x * 1.8;
      vec3 q = wall(ivec2(endpoints.zw));
      q -= vNormal * sizeSeed.x * 1.8;
      float t = float(gl_VertexID / 11) / 24.;
      float a = tau * float(gl_VertexID % 11) / 10.;
      float seed = sizeSeed.y;
      float drop = 0.078 * length(p - q) * (0.4 + seed);
      vec3 along = q - p - vec3(0., drop * 4. * (1. - 2.*t), 0.);
      vec3 x = normalize(cross(along, vec3(.17,1.,.04)));
      vec3 y = normalize(cross(x, along));
      vec3 n = x*cos(a) + y*sin(a);
      float ends = exp(-15.*min(t,1.-t));
      float bead = exp(-530. * pow(abs(t-0.29-0.39*seed), 2.));
      float r = sizeSeed.x * (0.83 + 4.6*ends + seed * bead * 1.65);
      vec3 c = mix(p,q,t) - vec3(0.,drop * 4.*t*(1.-t),0.);
      vNormal = normalize(n + normalize(along) * (1.-2.*t) * ends * 1.7);
      vTangent = normalize(along);
      vSurface = vec4(t, a, seed, ends);
      project(c + n*r);
    }
  `;

  const dropVertex = geometry + `
    layout(location=0) in vec4 drop;
    uniform float uWet;
    void main() {
      vec3 anchor = wall(ivec2(drop.xy));
      vec3 N = vNormal;
      vec3 T = vTangent;
      float angle = tau * float(gl_VertexID % 13) / 12.;
      float t = float(gl_VertexID / 13) / 6. * 1.85;
      float h = 0.49 + drop.w * 0.38;
      vec3 lateral = cos(angle)*T + sin(angle)*cross(N,T);
      vec3 offset = (sin(t)*lateral + h*(cos(t) - .17)*N) * drop.z;
      vNormal = normalize(h*sin(t)*lateral + cos(t)*N);
      vSurface = vec4(N,drop.w);
      project(anchor + offset * min(uWet*1.5, 1.));
    }
  `;

  const lighting = `#version 300 es
    precision highp float;
    in vec3 vPosition, vNormal, vTangent;
    in vec4 vSurface;
    uniform sampler2D uDetail;
    uniform mat3 uView;
    uniform float uLight, uWet;
    out vec4 frag;
    float sat(float v) { return clamp(v,0.,1.); }
    float falloff(float dist) {
      return (1. - smoothstep(2.65,4.69,dist)) * 3.15 * uLight / (1.04 + dist*dist);
    }
    // 以平方根编码保留小面积过曝的反光，供后面的镜头光晕使用。
    vec3 encode(vec3 c) { return sqrt(clamp(c / 9., 0., 1.)); }
  `;

  const wallFragment = lighting + `
    uniform sampler2D uRegion;
    uniform vec2 uChange;
    void main() {
      vec2 uv = vSurface.xy;
      vec2 mapSize = vec2(textureSize(uRegion,0));
      vec2 grid = vec2(uv.x, uv.y - (${CavityModel.start})/6.283185307)*mapSize.x;
      vec4 region = texture(uRegion, (grid+.5)/mapSize);
      float tone = (region.r-.5)*uChange.x;
      float growth = region.g*uChange.y;
      float capillary = region.b*max(uChange.x,growth);
      float depression = region.a*uChange.y;
      vec4 skin = texture(uDetail, uv * 4.);
      vec4 mottling = texture(uDetail, uv.yx * 2. + vec2(0.2,0.45));
      vec4 fine = texture(uDetail, uv * 13. + 0.4);
      float pigment = (skin.a - 0.5) + (mottling.a - 0.5)*0.86 + (fine.a-0.5)*0.35;
      float veins = skin.b * 0.89 + mottling.b * 0.82;
      float cavity = vSurface.z;
      float height = vSurface.w;
      float dist = length(vPosition);
      vec3 v = -vPosition / dist;
      vec3 N = normalize(vNormal);
      vec3 T = normalize(vTangent);
      vec3 B = normalize(cross(T, N));
      vec2 ripple = (skin.rg - 0.5) + 0.54*(mottling.gr - 0.5) + 0.56*(fine.rg - 0.5);
      vec3 n = normalize(N - (T*ripple.x + B*ripple.y) * (0.45 + 0.19*skin.a + .18*growth));
      float film = tone*.45 + uChange.x*(skin.a-.5)*.64 + .18*growth - .36*depression;
      float wet = uWet * (0.78 + 0.4*mottling.a) * (1.+film);
      float ao = clamp(exp(-1.75 * max(cavity + 0.07,0.)), 0.09, 1.);
      float pale = sat(0.12 + height*1.27 + pigment*1.18 - cavity*0.16);
      vec3 color = mix(vec3(.43,.028,.028), vec3(.94,.239,.14), pale);
      color *= 1. + pigment * vec3(.31,.46,.4);
      color *= 1. - veins * vec3(.23,.53,.34);
      color *= 1. + tone*vec3(.32,.93,.63);
      color = mix(color,vec3(.59,.054,.057)*(1.+.72*pigment),growth*(.64+.23*skin.a));
      color = mix(color,vec3(.85,.42,.23)*(1.+.58*pigment),depression);
      color *= 1. - capillary*vec3(.32,.71,.43);

      vec3 key = normalize(-vPosition + uView[0]*(-0.145) + uView[1]*0.135);
      vec3 fill = normalize(-vPosition + uView[0]*0.21 - uView[1]*0.07);
      float NoL = dot(n,key);
      float NoV = sat(dot(n,v));
      float diffuse = 0.72 * sat((NoL+0.23)/1.23) + 0.28*sat((dot(n,fill)+0.36)/1.36);
      vec3 scatter = vec3(.22,.072,.064) * (1.-diffuse) * (0.52+0.48*ao);
      vec3 tissue = color * (diffuse*mix(vec3(ao),vec3(sqrt(ao)),vec3(.42,.03,.01)) + scatter);

      // 两处近轴光源在湿润表面形成宽反射和锐利的亮斑。
      float nh = 1. - sat(dot(n,normalize(key + v)));
      float nh2 = 1. - sat(dot(n,normalize(fill + v)));
      float coat = .11 * exp2(-31.*nh) + .047 * exp2(-42.*nh2);
      float polish = (0.64 + skin.a) * (1.+film*.45);
      float points = 4.3*exp2(-950.*polish*nh) + 2.4*exp2(-1120.*polish*nh2);
      float glancing = pow(1.-NoV, 4.) * sat(.68 + dot(n,uView[1])*.45);
      vec3 sheen = (.095*glancing*vec3(1.,.38,.26) + vec3(1.,.94,.86)*(coat+points))
                   * wet * ao;
      vec3 c = (tissue + sheen) * falloff(dist);
      frag = vec4(encode(c + vec3(.0028,.00048,.00047)),1.);
    }
  `;

  const dropFragment = lighting + `
    void main() {
      vec3 v = normalize(-vPosition);
      vec3 n = normalize(vNormal);
      float edge = 1. - abs(dot(n,v));
      float highlight = 5. * pow(sat(dot(n,normalize(v+.15*uView[1]))),32.) +
                        2. * pow(sat(dot(n,normalize(v-.26*uView[0]))),59.);
      float rim = edge*edge * sat(dot(n,-uView[1]));
      vec3 base = vec3(.28,.057,.042)*(.25+.7*sat(dot(vSurface.xyz,v)));
      vec3 c = (base + vec3(1.,.83,.72) * (0.7*rim + highlight)) * falloff(length(vPosition));
      frag = vec4(encode(c), min(1.,uWet)*sat(.19 + edge*.3 + highlight) *
                  (1.-smoothstep(2.4,3.8,length(vPosition))));
    }
  `;

  const threadFragment = lighting + `
    void main() {
      vec3 v = normalize(-vPosition);
      vec3 n = normalize(vNormal);
      float edge = 1. - abs(dot(v,n));
      float line = pow(sat(dot(n, normalize(v + 0.38*uView[1]))), 14.);
      float bead = pow(sat(dot(n, normalize(v - 0.12*uView[0]))), 90.);
      float damp = sat(uWet);
      float gloss = (line * 0.36 + bead * 2.6 + edge*edge*0.48)*damp;
      vec3 c = (vec3(.48,.155,.086) + vec3(1.,.91,.75)*gloss) * falloff(length(vPosition));
      float alpha = (.25 + .39*edge + .4*sat(gloss)) * (1. - .93*vSurface.w);
      frag = vec4(encode(c),alpha*(1.-smoothstep(2.4,3.8,length(vPosition))));
    }
  `;

  const quad = `#version 300 es
    out vec2 vUv;
    void main() {
      vUv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
      gl_Position = vec4(vUv * 2. - 1., 0., 1.);
    }
  `;
  const screen = `#version 300 es
    precision highp float;
    in vec2 vUv;
    uniform sampler2D uScene;
    out vec4 frag;
    vec3 readColor(vec2 p) {
      vec3 c = texture(uScene, p).rgb;
      return c*c*9.;
    }
  `;
  const glow = screen + `
    void main() {
      vec2 d = 1./vec2(textureSize(uScene,0));
      vec3 c = readColor(vUv+d) + readColor(vUv-d) +
               readColor(vUv+vec2(d.x,-d.y)) + readColor(vUv+vec2(-d.x,d.y));
      frag = vec4(sqrt(c) / 6., 1.);
    }
  `;
  const lens = screen + `
    uniform sampler2D uGlow;
    vec3 soft(vec2 p) {
      vec3 c = texture(uGlow, p).rgb;
      return c*c*9.;
    }
    void main() {
      vec2 p = 2.*vUv-1.;
      float r2 = dot(p,p);
      vec2 uv = 0.5 + p * (0.442 + 0.029*r2);
      vec2 fringe = p*r2*0.00058;
      vec3 c = vec3(readColor(uv+fringe).r, readColor(uv).g, readColor(uv-fringe).b);
      vec2 d = 1.48 / vec2(textureSize(uGlow,0));
      vec3 blur = (soft(uv)*4. + 2.*(soft(uv+vec2(d.x,0.)) + soft(uv-vec2(d.x,0.)) +
        soft(uv+vec2(0.,d.y)) + soft(uv-vec2(0.,d.y))) + soft(uv+d) + soft(uv-d) +
        soft(uv+vec2(d.x,-d.y)) + soft(uv+vec2(-d.x,d.y))) / 16.;
      c = mix(c,blur,vec3(.24,.082,.061)) + max(blur-0.62,0.)*.22;
      c *= (1. - 0.32*smoothstep(.12,1.7,r2)) * (1. - 0.77*smoothstep(1.06,2.,r2));
      c = c * (1. + 0.23*c) / (0.94 + c*0.73);
      c = pow(c, vec3(0.48));
      float grain = fract(52.982 * fract(dot(gl_FragCoord.xy,vec2(.06711056,.00583715))));
      frag = vec4(c + (grain-0.5)*0.018, 1.);
    }
  `;
  return {wallVertex, wallFragment, threadVertex, threadFragment, dropVertex, dropFragment,
          quad, glow, lens};
})();
