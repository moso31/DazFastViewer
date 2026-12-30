"use strict";

function createRenderer(gl, model) {
  const {columns, rows, start, step} = CavityModel;
  const shader = CavityShaders;

  function compile(type, code) {
    const s = gl.createShader(type);
    gl.shaderSource(s, code);
    gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(s));
    return s;
  }

  function program(vertex, fragment, samplers) {
    const p = gl.createProgram();
    for (const s of [compile(gl.VERTEX_SHADER, vertex), compile(gl.FRAGMENT_SHADER, fragment)]) {
      gl.attachShader(p,s);
      gl.deleteShader(s);
    }
    if (vertex !== shader.quad) {
      gl.transformFeedbackVaryings(p, ["vPosition","vNormal","vSurface"], gl.INTERLEAVED_ATTRIBS);
    }
    gl.linkProgram(p);
    if (!gl.getProgramParameter(p,gl.LINK_STATUS)) throw Error(gl.getProgramInfoLog(p));
    gl.useProgram(p);
    const uniforms = {};
    for (let i=0; i<gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS); i++) {
      const name = gl.getActiveUniform(p,i).name;
      uniforms[name] = gl.getUniformLocation(p,name);
    }
    for (const [name,unit] of Object.entries(samplers)) {
      if (uniforms[name]) gl.uniform1i(uniforms[name],unit);
    }
    return {...uniforms, program:p};
  }

  const surface = program(shader.wallVertex, shader.wallFragment, {uFields:0, uDetail:1, uRegion:4});
  const thread = program(shader.threadVertex, shader.threadFragment, {uFields:0});
  const drop = program(shader.dropVertex, shader.dropFragment, {uFields:0});
  const glow = program(shader.quad, shader.glow, {uScene:2});
  const lens = program(shader.quad, shader.lens, {uScene:2, uGlow:3});

  function texture(unit, filter, wrap, target = gl.TEXTURE_2D) {
    gl.activeTexture(gl.TEXTURE0 + unit);
    const tex = gl.createTexture();
    gl.bindTexture(target,tex);
    gl.texParameteri(target, gl.TEXTURE_MIN_FILTER, filter);
    gl.texParameteri(target, gl.TEXTURE_MAG_FILTER, filter === gl.NEAREST ? gl.NEAREST : gl.LINEAR);
    gl.texParameteri(target, gl.TEXTURE_WRAP_S, wrap);
    gl.texParameteri(target, gl.TEXTURE_WRAP_T, wrap);
    return tex;
  }
  const array = gl.TEXTURE_2D_ARRAY;
  const fields = texture(0, gl.NEAREST, gl.CLAMP_TO_EDGE, array);
  gl.texStorage3D(array, 1, gl.RGBA32F, columns, rows, 5);
  [model.wall, ...model.folds].forEach((data,i) => {
    gl.texSubImage3D(array,0,0,0,i,columns,rows,1,gl.RGBA,gl.FLOAT,data);
  });
  texture(1, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
  const textureSize = Math.sqrt(model.texture.length / 4);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, textureSize, textureSize, 0,
                gl.RGBA, gl.UNSIGNED_BYTE, model.texture);
  gl.generateMipmap(gl.TEXTURE_2D);
  const regionMap = texture(4, gl.LINEAR, gl.REPEAT);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  gl.texStorage2D(gl.TEXTURE_2D,1,gl.RGBA8,columns,rows);

  // 表面和黏丝都用规则网格索引，顶点位置由着色器从半径场重建。
  function grid(width, height, data, stride) {
    const vao = gl.createVertexArray();
    gl.bindVertexArray(vao);
    const indices = new Uint32Array(width * height * 6);
    let k = 0;
    for (let j=0; j<height; ++j) {
      for (let i=0; i<width; ++i) {
        const a = j*(width+1)+i, b = a+width+1;
        indices[k++] = a; indices[k++] = a+1; indices[k++] = b;
        indices[k++] = b; indices[k++] = a+1; indices[k++] = b+1;
      }
    }
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, gl.createBuffer());
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, indices, gl.STATIC_DRAW);
    const instanceBuffer = data && gl.createBuffer();
    if (data) {
      gl.bindBuffer(gl.ARRAY_BUFFER, instanceBuffer);
      gl.bufferData(gl.ARRAY_BUFFER, data, gl.STATIC_DRAW);
      for (let i=0; i*4<stride; i++) {
        gl.enableVertexAttribArray(i);
        gl.vertexAttribPointer(i, i ? 2 : 4, gl.FLOAT, false, stride*4, i * 16);
        gl.vertexAttribDivisor(i, 1);
      }
    }
    gl.bindVertexArray(null);
    return {vao, width, height, count:indices.length, instanceBuffer, instances:data ? data.length/stride : 1};
  }
  const mesh = grid(columns, rows-1);
  const threads = model.strands.map(s => grid(10,24,s,6));
  const drops = grid(12,6,model.drops,4);
  let region;
  function updateMixture(data) {
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(array,fields);
    gl.texSubImage3D(array,0,0,0,4,columns,rows,1,gl.RGBA,gl.FLOAT,data.mixed);
    gl.activeTexture(gl.TEXTURE4);
    gl.bindTexture(gl.TEXTURE_2D,regionMap);
    region = data.region;
    gl.texSubImage2D(gl.TEXTURE_2D,0,0,0,columns,rows,gl.RGBA,gl.UNSIGNED_BYTE,region);
    if (!threads[3]) threads.push(grid(10,24,data.links,6));
    else {
      gl.bindBuffer(gl.ARRAY_BUFFER,threads[3].instanceBuffer);
      gl.bufferData(gl.ARRAY_BUFFER,data.links,gl.DYNAMIC_DRAW);
      threads[3].instances = data.links.length/6;
    }
  }
  updateMixture(model);

  function target(unit, hasDepth) {
    const tex = texture(unit, gl.LINEAR, gl.CLAMP_TO_EDGE);
    const frame = gl.createFramebuffer();
    const depth = hasDepth && gl.createRenderbuffer();
    function resize(w,h) {
      gl.activeTexture(gl.TEXTURE0 + unit);
      gl.bindTexture(gl.TEXTURE_2D, tex);
      gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA8,w,h,0,gl.RGBA,gl.UNSIGNED_BYTE,null);
      gl.bindFramebuffer(gl.FRAMEBUFFER,frame);
      gl.framebufferTexture2D(gl.FRAMEBUFFER,gl.COLOR_ATTACHMENT0,gl.TEXTURE_2D,tex,0);
      if (depth) {
        gl.bindRenderbuffer(gl.RENDERBUFFER,depth);
        gl.renderbufferStorage(gl.RENDERBUFFER,gl.DEPTH_COMPONENT24,w,h);
        gl.framebufferRenderbuffer(gl.FRAMEBUFFER,gl.DEPTH_ATTACHMENT,gl.RENDERBUFFER,depth);
      }
      if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE)
        throw Error("无法创建离屏缓冲区");
    }
    return {frame, resize};
  }
  const scene = target(2,true), blur = target(3,false);
  let width, height, smallW, smallH;

  function resize() {
    const w = Math.max(1,gl.canvas.clientWidth), h = Math.max(1,gl.canvas.clientHeight);
    const scale = Math.min(2, Math.max(1.35,devicePixelRatio), Math.sqrt(4100000 / (w*h)));
    const nextW = Math.round(w*scale), nextH = Math.round(h*scale);
    if (width === nextW && height === nextH) return;
    gl.canvas.width = width = nextW;
    gl.canvas.height = height = nextH;
    smallW = Math.ceil(width/4);
    smallH = Math.ceil(height/4);
    scene.resize(width,height);
    blur.resize(smallW,smallH);
  }

  function camera({yaw,pitch,zoom}) {
    const cy = Math.cos(yaw), sy = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch);
    const view = [cy,0,-sy, -sy*sp,cp,-cy*sp, sy*cp,sp,cy*cp];
    const ratio = width / height, f = zoom * 1.27 * Math.max(1,ratio/1.9) * Math.min(1,ratio*1.25);
    return {view,ratio,f};
  }

  function render(state) {
    resize();
    const {travel,phase,motion,relief,wet,light,weights} = state;
    const {view,ratio,f} = camera(state);
    function use(pass) {
      gl.useProgram(pass.program);
      gl.uniformMatrix3fv(pass.uView,false,view);
      gl.uniform2f(pass.uLens,f/ratio,f);
      gl.uniform1f(pass.uTravel,travel);
      gl.uniform1f(pass.uPhase,phase);
      gl.uniform1f(pass.uMotion,motion);
      gl.uniform1f(pass.uRelief,relief);
      gl.uniform1f(pass.uWet,wet);
      gl.uniform1f(pass.uLight,light);
      gl.uniform4fv(pass.uWeights,weights);
      if (pass.uChange) gl.uniform2f(pass.uChange,weights[3]*state.variation,weights[3]*state.mass);
    }
    gl.bindFramebuffer(gl.FRAMEBUFFER,scene.frame);
    gl.viewport(0,0,width,height);
    gl.clearColor(.018,.007,.006,1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.enable(gl.DEPTH_TEST);
    use(surface);
    gl.bindVertexArray(mesh.vao);
    const first = Math.max(0,Math.floor((travel-start-2.1)/step));
    const last = Math.min(rows-1,Math.ceil((travel-start+4.7)/step));
    gl.drawElements(gl.TRIANGLES,(last-first)*columns*6,gl.UNSIGNED_INT,first*columns*24);

    if (state.strands || wet > 0) {
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);
      gl.depthMask(false);
      gl.enable(gl.CULL_FACE);
      if (state.strands) {
        use(thread);
        threads.forEach(({vao,count,instances},index) => {
          if (weights[index] < 0.5) return;
          gl.bindVertexArray(vao);
          gl.drawElementsInstanced(gl.TRIANGLES,count,gl.UNSIGNED_INT,0,instances);
        });
      }
      if (wet > 0) {
        use(drop);
        gl.bindVertexArray(drops.vao);
        gl.drawElementsInstanced(gl.TRIANGLES,drops.count,gl.UNSIGNED_INT,0,drops.instances);
      }
      gl.disable(gl.CULL_FACE);
      gl.depthMask(true);
      gl.disable(gl.BLEND);
    }
    gl.bindVertexArray(null);
    gl.disable(gl.DEPTH_TEST);
    gl.bindFramebuffer(gl.FRAMEBUFFER,blur.frame);
    gl.viewport(0,0,smallW,smallH);
    gl.useProgram(glow.program);
    gl.drawArrays(gl.TRIANGLES,0,3);
    gl.bindFramebuffer(gl.FRAMEBUFFER,null);
    gl.viewport(0,0,width,height);
    gl.useProgram(lens.program);
    gl.drawArrays(gl.TRIANGLES,0,3);
  }

  // 观察和导出都通过变换反馈取回着色器产生的真实顶点。
  function vertices(pass,{vao,instances},first,n) {
    const data = new Float32Array(n*instances*10);
    const buffer = gl.createBuffer();
    gl.enable(gl.RASTERIZER_DISCARD);
    try {
      gl.bindBuffer(gl.TRANSFORM_FEEDBACK_BUFFER, buffer);
      gl.bufferData(gl.TRANSFORM_FEEDBACK_BUFFER, data.byteLength, gl.STREAM_READ);
      gl.bindBufferBase(gl.TRANSFORM_FEEDBACK_BUFFER,0,buffer);
      gl.useProgram(pass.program);
      gl.bindVertexArray(vao);
      gl.beginTransformFeedback(gl.POINTS);
      gl.drawArraysInstanced(gl.POINTS,first,n,instances);
      gl.endTransformFeedback();
      gl.getBufferSubData(gl.TRANSFORM_FEEDBACK_BUFFER,0,data);
      return data;
    } finally {
      gl.bindBufferBase(gl.TRANSFORM_FEEDBACK_BUFFER,0,null);
      gl.deleteBuffer(buffer);
      gl.bindVertexArray(null);
      gl.disable(gl.RASTERIZER_DISCARD);
    }
  }

  function aimAt(site,travel,state) {
    gl.useProgram(surface.program);
    gl.uniform1f(surface.uTravel,travel);
    gl.uniform1f(surface.uRelief,state.relief);
    gl.uniform4f(surface.uWeights,0,0,0,1);
    const column = Math.round(site.angle/step);
    const row = Math.round((site.z-start)/step);
    const [x,y,z] = vertices(surface,mesh,row*(columns+1)+column,1);
    return {yaw:Math.atan2(x,z),pitch:Math.atan2(y,Math.hypot(x,z))};
  }

  function capture(state) {
    render(state);
    const parts = [];
    function read(kind,pass,grid) {
      const {width,height,instances} = grid;
      if (!instances) return;
      const data = vertices(pass,grid,0,(width+1)*(height+1));
      parts.push({kind, data, width, height, instances});
    }
    read("内壁",surface,mesh);
    if (state.strands) {
      const i = state.weights.indexOf(Math.max(...state.weights));
      if (state.weights[i] >= 0.5) read("黏丝",thread,threads[i]);
    }
    if (state.wet > 0) read("液滴",drop,drops);
    if (gl.getError() !== gl.NO_ERROR) throw Error("无法读取模型顶点");
    return {parts, ...camera(state), wet:state.wet, region,
            variation:state.weights[3]*state.variation,mass:state.weights[3]*state.mass};
  }
  return {render,capture,updateMixture,aimAt};
}
