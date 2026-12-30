"use strict";

// 静态 glTF 模型使用当前帧的几何和相机。顶点色与粗糙度近似网页的组织材质。
function modelFile({parts, view, ratio, f, wet, region, variation, mass}) {
  const chunks = [];
  const gltf = {
    asset: {version:"2.0", generator:"有机内壁"},
    scene: 0, scenes: [{nodes:[]}], nodes:[], meshes:[], materials:[],
    cameras: [{type:"perspective", perspective:{aspectRatio:ratio, yfov:2*Math.atan(1/f), znear:0.01}}],
    accessors:[], bufferViews:[], buffers:[{byteLength:0}]
  };

  function accessor(data, type, size, extra = {}) {
    const bufferView = gltf.bufferViews.length;
    const buffer = gltf.buffers[0];
    const componentType = data instanceof Float32Array ? 5126 : data instanceof Uint32Array ? 5125 : 5121;
    gltf.bufferViews.push({buffer:0,byteOffset:buffer.byteLength,byteLength:data.byteLength});
    gltf.accessors.push({bufferView, componentType, count:data.length/size, type, ...extra});
    buffer.byteLength += data.byteLength;
    chunks.push(data);
    return gltf.accessors.length-1;
  }

  for (const {kind, data, width:w, height:h, instances} of parts) {
    // 圆周接缝共用顶点。每颗液滴的顶端收成一点，避免零面积三角形。
    const drop = kind === "液滴", wall = kind === "内壁";
    const stride = (h+1)*w - (drop ? w-1 : 0);
    const count = stride*instances;
    const positions = new Float32Array(count*3), normals = new Float32Array(count*3);
    const colors = wall && new Uint8ClampedArray(count*4);
    const indices = new Uint32Array(instances*w*(6*h - (drop ? 3 : 0)));
    const min = [Infinity,Infinity,Infinity], max = [-Infinity,-Infinity,-Infinity];
    let k = 0, t = 0;
    for (let n=0; n<instances; n++) {
      for (let y=0; y<=h; y++) {
        const tip = drop && y === 0;
        const ring = k;
        for (let x=0; x<(tip ? 1 : w); x++,k++) {
          const p = ((n*(h+1)+y)*(w+1) + x)*10;
          // WebGL 镜头向 +Z 前进，glTF 镜头朝 -Z。
          for (let axis=0; axis<3; axis++) {
            const sign = axis === 2 ? -1 : 1;
            const value = sign*data[p+axis];
            positions[3*k+axis] = value;
            normals[3*k+axis] = sign*data[p+axis+3];
            min[axis] = Math.min(min[axis],value);
            max[axis] = Math.max(max[axis],value);
          }
          if (wall) {
            const tint = Math.max(0,Math.min(1,0.12+1.27*data[p+9]-0.16*data[p+8]));
            const tone = (region[k*4]/255-.5)*variation;
            const blush = region[k*4+1]/255*mass;
            const vessels = region[k*4+2]/255*Math.max(variation,blush);
            const pale = region[k*4+3]/255*mass;
            const pigment = (base,shade,red,light,vein) => {
              const c = base*(1+tone*shade);
              const colored = c+(red-c)*blush*.72;
              return (colored+(light-colored)*pale)*(1-vessels*vein);
            };
            colors[k*4] = pigment(109+130*tint,.32,150,217,.32);
            colors[k*4+1] = pigment(7+54*tint,.93,14,107,.71);
            colors[k*4+2] = pigment(7+29*tint,.63,15,59,.43);
            colors[k*4+3] = 255;
          }
          if (!y) continue;
          const next = ring+(x+1)%w;
          if (drop && y === 1) {
            indices[t++] = ring-1;
          } else {
            indices[t++] = k-w; indices[t++] = next-w; indices[t++] = k;
            indices[t++] = next-w;
          }
          indices[t++] = next; indices[t++] = k;
        }
      }
    }
    if (!min.every(Number.isFinite) || !max.every(Number.isFinite) || min[0] === max[0])
      throw Error("模型几何数据无效");

    const attributes = {
      POSITION:accessor(positions,"VEC3",3,{min,max}),
      NORMAL:accessor(normals,"VEC3",3)
    };
    if (wall) attributes.COLOR_0 = accessor(colors,"VEC4",4,{normalized:true});
    const material = gltf.materials.length;
    gltf.materials.push({
      name:kind, doubleSided:true, alphaMode:wall ? "OPAQUE" : "BLEND",
      pbrMetallicRoughness:{
        baseColorFactor:wall ? [1,1,1,1] : [1,0.68,0.56,drop ? 0.24 : 0.46],
        metallicFactor:0, roughnessFactor:wall ? Math.max(0.12,0.56-wet*0.36) : 0.11
      }
    });
    const mesh = gltf.meshes.length;
    gltf.meshes.push({name:kind,primitives:[{attributes,indices:accessor(indices,"SCALAR",1),material}]});
    gltf.nodes.push({name:kind,mesh});
  }
  const v = view;
  gltf.nodes.push({name:"观察视角",camera:0,matrix:[
    v[0],v[1],-v[2],0, v[3],v[4],-v[5],0, -v[6],-v[7],v[8],0, 0,0,0,1
  ]});
  gltf.scenes[0].nodes = gltf.nodes.map((_,i) => i);

  const json = new TextEncoder().encode(JSON.stringify(gltf));
  const padding = new Uint8Array((4-json.length%4)%4).fill(32);
  const jsonSize = json.length+padding.length, binSize = gltf.buffers[0].byteLength;
  const header = new Uint32Array([0x46546c67,2,28+jsonSize+binSize,jsonSize,0x4e4f534a]);
  const binary = new Uint32Array([binSize,0x004e4942]);
  return new Blob([header,json,padding,binary,...chunks],{type:"model/gltf-binary"});
}
