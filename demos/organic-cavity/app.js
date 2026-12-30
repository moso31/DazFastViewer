"use strict";

(() => {
  const find = id => document.getElementById(id);
  const canvas = find("viewport"), overlay = find("overlay"), panel = find("panel");
  const position = find("position"), cruise = find("cruise"), toast = find("toast");
  const modes = [...document.querySelectorAll("[data-mode]")].sort((a,b) => a.dataset.mode-b.dataset.mode);
  const mixed = 3, defaultSeed = 8327;
  const options = {seed:defaultSeed};
  let sites = [], focusIndex = 0, appliedSeed = defaultSeed;
  const clamp = (v,min,max) => Math.max(min,Math.min(max,v));
  const reduced = matchMedia("(prefers-reduced-motion: reduce)").matches;
  const length = CavityModel.travel;
  const home = () => ({travel:3.24, yaw:innerWidth < innerHeight ? -0.18 : -0.265, pitch:0.035});
  const target = home();
  const state = {...target, weights:[0,0,0,1], phase:0, strands:true};
  let selected = mixed, running = false, travelPhase = 0;
  let renderer, frame, last, toastTimer, wheelTarget;

  function notify(message) {
    toast.hidden = false;
    toast.textContent = message;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { toast.hidden = true; }, 2100);
  }
  function fill(range) {
    const ratio = (range.valueAsNumber - Number(range.min)) / (range.max - range.min);
    range.style.setProperty("--fill", (ratio * 100) + "%");
  }
  function syncPosition() {
    position.value = Math.round(target.travel / length * 1000);
    position.setAttribute("aria-valuetext", Math.round(position.value / 10) + "%");
    fill(position);
  }

  // 关闭蠕动并停下镜头后不再逐帧重绘。
  function requestFrame() {
    if (renderer && !frame) frame = requestAnimationFrame(animate);
  }
  function animate(now) {
    const dt = Math.min(0.085, (now - (last || now - 16)) / 1000);
    last = now;
    frame = 0;
    if (running) {
      travelPhase = (travelPhase + dt * 0.065) % (Math.PI * 2);
      const z = target.travel = length * (1 - Math.cos(travelPhase)) / 2;
      target.yaw = 0.22*Math.cos(z + 0.91) + 0.17*Math.sin(3*travelPhase);
      target.pitch = 0.12*Math.cos(1.18*z + 0.85) + 0.12*Math.sin(5*travelPhase);
      syncPosition();
    }
    if (state.motion > 0) state.phase = (state.phase + dt*0.94) % (2*Math.PI);
    let active = running || state.motion > 0;
    function approach(current,goal,speed) {
      if (reduced || Math.abs(goal-current) < 0.0001) return goal;
      active = true;
      return goal + (current-goal)*Math.exp(-dt*speed);
    }
    for (const key of ["yaw","pitch","travel"]) {
      state[key] = approach(state[key],target[key],running ? 3.2 : 18);
    }
    for (let i=0; i<modes.length; i++) {
      state.weights[i] = approach(state.weights[i], Number(i === selected), 7.8);
    }
    renderer.render(state);
    if (active) requestFrame();
  }

  function setCruise(on) {
    if (running === on) return;
    running = on;
    if (on) {
      const a = Math.acos(1 - 2 * clamp(state.travel/length,0,1));
      travelPhase = travelPhase > Math.PI ? Math.PI*2 - a : a;
    } else {
      for (const key of ["yaw","pitch","travel"]) target[key] = state[key];
      syncPosition();
    }
    cruise.setAttribute("aria-pressed", String(on));
    cruise.querySelector("use").setAttribute("href",on ? "#pause" : "#play");
    find("tourLabel").textContent = on ? "暂停巡游" : "自动巡游";
    requestFrame();
  }
  function move(delta) {
    setCruise(false);
    target.travel = clamp(target.travel + delta,0,length);
    syncPosition();
    requestFrame();
  }
  function turn(dx,dy) {
    setCruise(false);
    target.yaw = clamp(target.yaw + dx,-1.16,1.16);
    target.pitch = clamp(target.pitch + dy,-1.03,1.03);
    requestFrame();
  }
  function resetView() {
    setCruise(false);
    Object.assign(target,home());
    setValue(find("zoom"),100);
    syncPosition();
  }
  function showPanel(on) {
    panel.hidden = !on;
    find("settings").setAttribute("aria-expanded",String(on));
  }
  function showMix(on) {
    find("mixPane").hidden = !on;
    find("renderPane").hidden = on;
    find("mixTab").setAttribute("aria-pressed",String(on));
    find("renderTab").setAttribute("aria-pressed",String(!on));
    if (on) setMode(mixed);
  }
  function setMode(i) {
    selected = i;
    if (i !== mixed) showMix(false);
    modes.forEach((button,j) => button.setAttribute("aria-pressed",String(j===i)));
    requestFrame();
  }

  function inspectNext() {
    if (!sites.length) return;
    if (!options.mass || !state.relief) {
      notify("请先调高局部肿块和隆起幅度");
      return;
    }
    setCruise(false);
    setMode(mixed);
    showPanel(false);
    const site = sites[focusIndex];
    const labels = {cluster:"分叶状隆起",pit:"浅凹与隆起边缘",dome:"平滑鼓包"};
    notify(labels[site.type] + "  " + (focusIndex+1) + " / " + sites.length);
    focusIndex = (focusIndex+1)%sites.length;
    // 按当前中心线和局部顶点半径定位，保留一点观察周边褶皱的距离。
    target.travel = clamp(site.z-1.08,0,length);
    const aim = renderer.aimAt(site,target.travel,state);
    target.yaw = aim.yaw;
    target.pitch = aim.pitch;
    setValue(find("zoom"),site.type === "cluster" ? 154 : 176);
    syncPosition();
  }

  function setValue(range,value) {
    range.value = value;
    range.dispatchEvent(new Event("input"));
  }
  const parameters = [
    ["relief","隆起幅度",0,130,80],
    ["wet","表面湿度",0,160,90],
    ["light","照明强度",25,175,115],
    ["motion","蠕动幅度",0,100,reduced ? 0 : 45],
    ["zoom","镜头倍率",100,320,100]
  ];
  const mixtureParameters = [
    ["network","网状权重",0,100,100],
    ["pleats","褶皱权重",0,100,83],
    ["bulbs","囊状权重",0,100,71],
    ["variation","分布差异",0,100,92],
    ["mass","局部肿块",0,100,100]
  ];
  function slider([key,name,min,max,initial],mixing) {
    const row = document.createElement("div");
    row.className = "setting";
    row.innerHTML = `<label for="${key}">${name}<output for="${key}"></output></label>
      <input type="range" id="${key}" min="${min}" max="${max}" step="1">`;
    find(mixing ? "combination" : "controls").append(row);
    const range = find(key);
    range.defaultValue = initial;
    range.oninput = () => {
      const values = mixing ? options : state;
      values[key] = range.valueAsNumber / 100;
      const value = key === "zoom" ? state[key].toFixed(2)+"×" : range.value + "%";
      row.querySelector("output").value = value;
      range.setAttribute("aria-valuetext", value);
      fill(range);
      if (mixing) scheduleMixture();
      else requestFrame();
    };
    setValue(range,initial);
  }
  parameters.forEach(p => slider(p,false));
  mixtureParameters.forEach(p => slider(p,true));
  find("renderTab").onclick = () => showMix(false);
  find("mixTab").onclick = () => showMix(true);
  find("feature").onclick = inspectNext;
  find("seed").value = defaultSeed;
  function chooseSeed(seed) {
    options.seed = seed;
    focusIndex = 0;
    find("seed").value = seed;
    setMode(mixed);
    scheduleMixture();
  }
  find("seedForm").onsubmit = e => {
    e.preventDefault();
    chooseSeed(Number(find("seed").value));
  };
  find("shuffle").onclick = () => chooseSeed((options.seed+1+Math.floor(Math.random()*999999))%1000000);
  find("strands").onchange = e => { state.strands = e.target.checked; requestFrame(); };
  find("defaults").onclick = () => {
    const mixing = !find("mixPane").hidden;
    for (const range of find(mixing ? "combination" : "controls").querySelectorAll("input")) {
      setValue(range,range.defaultValue);
    }
    if (mixing) chooseSeed(defaultSeed);
    else state.strands = find("strands").checked = true;
  };
  modes.forEach((button,i) => { button.onclick = () => setMode(i); });
  find("reset").onclick = resetView;
  cruise.onclick = () => setCruise(!running);
  position.oninput = () => {
    const z = position.valueAsNumber * length / 1000;
    setCruise(false);
    target.travel = z;
    syncPosition();
    requestFrame();
  };
  syncPosition();
  find("settings").onclick = () => showPanel(panel.hidden);
  find("dismiss").onclick = () => { showPanel(false); find("settings").focus(); };

  // 滚轮只影响最后一次点击的画面或参数。悬停、切换标签焦点都不会改值。
  document.addEventListener("pointerdown", e => {
    wheelTarget = e.target.closest("label")?.control || e.target;
    if (!panel.contains(e.target) && !find("settings").contains(e.target)) showPanel(false);
  });
  window.addEventListener("blur", () => { wheelTarget = null; });
  for (const range of document.querySelectorAll('input[type="range"]')) {
    range.onwheel = e => {
      if (wheelTarget !== range || e.ctrlKey || !e.deltaY) return;
      e.preventDefault();
      setValue(range,range.valueAsNumber - Math.sign(e.deltaY) * (range === position ? 16 : 2));
    };
  }
  canvas.onwheel = e => {
    if (e.ctrlKey) return;
    if (wheelTarget !== canvas) {
      notify("先点击画面，再用滚轮进退");
      return;
    }
    e.preventDefault();
    const scale = e.deltaMode === 0 ? 0.00135 : 0.045;
    move(clamp(-e.deltaY * scale,-0.35,0.35));
  };

  const pointers = new Map();
  const pinchDistance = () => {
    const [a,b] = pointers.values();
    return Math.hypot(a.x-b.x,a.y-b.y);
  };
  let pinch, pinchZoom;
  canvas.onpointerdown = e => {
    if (e.button !== 0 || pointers.size >= 2) return;
    canvas.setPointerCapture(e.pointerId);
    pointers.set(e.pointerId,{x:e.clientX,y:e.clientY});
    if (pointers.size === 2) {
      pinch = Math.max(pinchDistance(),1);
      pinchZoom = state.zoom;
    }
  };
  canvas.onpointermove = e => {
    const point = pointers.get(e.pointerId);
    if (!point) return;
    const dx = point.x - e.clientX, dy = e.clientY - point.y;
    point.x = e.clientX;
    point.y = e.clientY;
    if (pointers.size === 2) {
      setValue(find("zoom"),100*pinchZoom*pinchDistance()/pinch);
    } else if (dx || dy) {
      const speed = 2.1 / (Math.min(innerWidth,innerHeight) * state.zoom);
      turn(dx*speed,dy*speed);
    }
  };
  canvas.onlostpointercapture = e => pointers.delete(e.pointerId);

  function showInterface() {
    overlay.hidden = false;
    find("leave").hidden = toast.hidden = true;
  }
  find("leave").onclick = showInterface;
  async function fullscreen() {
    if (!find("leave").hidden) return showInterface();
    try {
      if (document.fullscreenElement) await document.exitFullscreen();
      else await document.documentElement.requestFullscreen();
    } catch {
      if (document.fullscreenElement) return notify("请按 Esc 退出全屏");
      showPanel(false);
      overlay.hidden = true;
      find("leave").hidden = false;
      notify("已铺满浏览器窗口，点击右上角恢复界面");
    }
  }
  find("fullscreen").onclick = fullscreen;
  document.onfullscreenchange = () => {
    const button = find("fullscreen"), full = Boolean(document.fullscreenElement);
    button.querySelector("use").setAttribute("href",full ? "#shrink" : "#expand");
    button.title = full ? "退出全屏 (F)" : "全屏 (F)";
    button.setAttribute("aria-label",button.title);
    requestFrame();
  };
  function save(blob,extension) {
    const link = document.createElement("a");
    link.href = URL.createObjectURL(blob);
    const seed = selected === mixed ? "-" + appliedSeed : "";
    link.download = "有机内壁-" + modes[selected].textContent + seed + "-" + Date.now() + extension;
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href),5000);
  }
  find("snapshot").onclick = () => {
    renderer.render(state);
    canvas.toBlob(blob => {
      if (!blob) return notify("无法保存图片");
      save(blob,".png");
      notify("已生成无界面截图");
    },"image/png");
  };
  find("export").onclick = () => {
    try {
      save(modelFile(renderer.capture(state)),".glb");
      notify("已生成当前帧的静态 GLB 模型");
    } catch (error) {
      console.error(error);
      notify("模型导出失败，请刷新页面后重试");
    }
  };
  document.addEventListener("keydown",e => {
    if (e.altKey || e.ctrlKey || e.metaKey) return;
    wheelTarget = null;
    if (e.key === "Escape") {
      if (renderer) showInterface();
      showPanel(false);
      return;
    }
    if (!renderer || e.target === find("seed")) return;
    if (e.key === " " && e.target.closest("input, button")) return;
    if (e.key.startsWith("Arrow") && e.target.matches("input")) return;
    switch (e.key.toLowerCase()) {
      case " ": if (!e.repeat) setCruise(!running); break;
      case "r": resetView(); break;
      case "f": if (!e.repeat) fullscreen(); break;
      case "c": if (!e.repeat) find("feature").click(); break;
      case "g": if (!e.repeat) find("shuffle").click(); break;
      case "h":
        if (e.repeat) return;
        if (overlay.hidden) showInterface();
        else {
          overlay.hidden = true;
          notify("按 H 显示界面");
        }
        break;
      case "arrowleft": turn(-0.045,0); break;
      case "arrowright": turn(0.045,0); break;
      case "arrowup": turn(0,0.045); break;
      case "arrowdown": turn(0,-0.045); break;
      case "w": move(.07); break;
      case "s": move(-.07); break;
      case "1": case "2": case "3": case "4": setMode(Number(e.key)-1); break;
      default: return;
    }
    e.preventDefault();
  });

  // 工作线程缓存已生成的区域，只回传本次改变的网格数据。
  let worker, pending = false, revision = 0, timer;
  function makeWorker() {
    const code = `const buildMixture = ${buildMixture.toString()};
      const engine = (${cavityModel.toString()})();
      self.onmessage = ({data:{settings,full}}) => {
        const m = engine.create(settings,full);
        const buffers = [m.mixed,m.links,m.region];
        if (full) buffers.push(m.wall,...m.folds,...m.strands,m.drops,m.texture);
        self.postMessage(m,buffers.map(value=>value.buffer));
      };`;
    const url = URL.createObjectURL(new Blob([code],{type:"text/javascript"}));
    try {
      return new Worker(url);
    } finally {
      URL.revokeObjectURL(url);
    }
  }
  async function generate(settings,full) {
    try {
      if (worker === null) return CavityModel.create(settings,full);
      worker ??= makeWorker();
      return await new Promise((resolve,reject) => {
        worker.onmessage = e => resolve(e.data);
        worker.onerror = reject;
        worker.postMessage({settings,full});
      });
    } catch {
      worker?.terminate();
      worker = null;
      return CavityModel.create(settings,full);
    }
  }

  function applySettings(model,settings) {
    sites = model.sites;
    appliedSeed = settings.seed;
    state.variation = settings.variation;
    state.mass = settings.mass;
  }
  function busy(on) {
    for (const id of ["snapshot","export","feature","shuffle"]) find(id).disabled = on;
    find("shuffle").setAttribute("aria-busy",String(on));
  }
  function scheduleMixture() {
    if (!renderer) return;
    revision++;
    busy(true);
    if (!pending && !timer) timer = setTimeout(regenerate,32);
  }
  async function regenerate() {
    timer = 0;
    if (pending || !renderer) return;
    const version = revision, settings = {...options}, current = renderer;
    pending = true;
    try {
      const data = await generate(settings,false);
      if (settings.seed !== options.seed || current !== renderer) return;
      current.updateMixture(data);
      if (appliedSeed !== settings.seed) notify("自然混合 · 布局 " + settings.seed);
      applySettings(data,settings);
      requestFrame();
    } catch (error) {
      console.error(error);
      notify("生成失败，已保留上一组内壁");
    } finally {
      pending = false;
      if (version !== revision && current === renderer) regenerate();
      else busy(false);
    }
  }

  function failure(message) {
    renderer = null;
    clearTimeout(timer);
    timer = 0;
    pending = false;
    worker?.terminate();
    worker = undefined;
    cancelAnimationFrame(frame);
    frame = 0;
    find("loading").hidden = overlay.hidden = true;
    find("leave").hidden = true;
    find("failure").textContent = message;
    find("failure").hidden = false;
  }
  async function start() {
    const gl = canvas.getContext("webgl2",{alpha:false,antialias:false,powerPreference:"high-performance"});
    if (!gl) {
      failure("需要 WebGL 2 才能渲染。请开启浏览器的硬件加速并刷新页面。");
      return;
    }
    try {
      const settings = {...options};
      const model = await generate(settings,true);
      if (gl.isContextLost()) return;
      applySettings(model,settings);
      renderer = createRenderer(gl,model);
      busy(false);
      renderer.render(state);
      find("loading").hidden = find("failure").hidden = true;
      overlay.hidden = false;
      document.body.dataset.ready = "true";
      requestFrame();
    } catch (error) {
      console.error(error);
      failure("三维场景初始化失败，请使用支持 WebGL 2 的浏览器并刷新页面。");
    }
  }
  canvas.addEventListener("webglcontextlost",e => {
    e.preventDefault();
    failure("图形设备连接已中断，等待浏览器恢复。");
  });
  canvas.addEventListener("webglcontextrestored",start);
  window.addEventListener("resize",requestFrame);
  start();
})();
