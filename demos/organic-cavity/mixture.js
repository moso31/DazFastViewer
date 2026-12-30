"use strict";

// 先在展开的洞壁上生成连续区域，拖动权重时只需重新合成这些区域。
function buildMixture({columns, rows, start, step, noise, randomSource, clamp}, base, shapes, seed) {
  const tau = Math.PI*2, count = base.length;
  const rand = randomSource(Math.imul(seed, 2654435761) >>> 0);
  const between = (a,b) => a + (b-a)*rand();
  const smooth = t => { t = clamp(t); return t*t*(3-2*t); };
  const field = () => new Float32Array(count);
  const samples = [field(),field(),field()];
  const domains = [field(),field(),field()];
  const scale = field(), contours = field(), footprint = field(), growth = field();
  // 颜色变化、结节、分支细脉、浅色凹陷四个通道共用壁面坐标。
  const region = new Uint8Array(count*4);
  const shift = rand(), offset = between(0,180);
  const shifts = shapes.map(() => between(0,columns));
  const skew = between(-0.26,0.26);

  function sample(data, x, y) {
    x = (x + 4*columns) % columns;
    y = Math.max(0,Math.min(rows-1.01,y));
    const i = Math.floor(x), j = Math.floor(y);
    const a = x-i, b = y-j, l = j*columns+i, r = j*columns+(i+1)%columns;
    return (data[l]*(1-a) + data[r]*a)*(1-b) +
           (data[l+columns]*(1-a) + data[r+columns]*a)*b;
  }

  // 给各段留出相对平缓的表面，较厚的斜向皱襞只从一侧伸入管腔。
  const bands = [1.42,3.68,5.57,7.55].map(z => ({
    z:z+between(-.51,.51), angle:rand()*tau, width:between(.115,.24),
    tilt:between(-.45,.45), height:between(.12,.25)
  }));
  for (let j=0; j<rows; j++) {
    const z = start+j*step, v = z/tau;
    for (let i=0; i<columns; i++) {
      const k = j*columns+i, u = i/columns, t = u+shift;
      const wave = (f,h,s) => noise(t*f,v*h+offset+s,f);
      const a = wave(3,3,0), b = wave(5,4,15), c = wave(4,5,28);
      const fine = wave(13,11,44);
      const x = i + columns*(.051*a + .016*b + .0035*fine + skew*v);
      const y = j + columns*(.054*c + .013*wave(8,9,5) + .004*fine);
      samples[0][k] = sample(shapes[0],x+shifts[0],y);
      samples[1][k] = sample(shapes[1],x+shifts[1]+25*c,y-12*a);
      samples[2][k] = sample(shapes[2],x+shifts[2]-19*b,y+28*a);
      // 有向性不同的连续权重使网脊、皱襞与囊泡各有主导区域。
      const axis = t*tau + z*.83 + 1.55*c;
      domains[0][k] = Math.exp(2.45*Math.cos(axis) + 3.6*wave(4,4,81) + 1.1*b);
      domains[1][k] = Math.exp(2.45*Math.cos(axis+2.09) + 3.6*wave(4,4,91) - 1.3*a);
      domains[2][k] = Math.exp(2.45*Math.cos(axis-2.09) + 3.6*wave(4,4,46) + 1.2*c);
      const quiet = smooth((wave(3,3,112) - .06)*1.8);
      scale[k] = (1.15 + .34*b + .2*fine)*(1 - .8*quiet);
      let h = .112*a + .066*c + .027*fine - .045*quiet;
      for (const band of bands) {
        const dz = z - band.z;
        if (Math.abs(dz) > 1.6) continue;
        const angle = u*tau - band.angle;
        const d = (dz + band.tilt*Math.sin(angle) + .085*b) / band.width;
        h += band.height * smooth(.42 + .67*Math.cos(angle)) *
             (Math.exp(-d*d) - .26*Math.exp(-2*(d+.98)**2));
      }
      contours[k] = h;
      region[k*4] = Math.round(255*clamp(.5 + .26*a + .22*wave(5,5,138) + .13*fine));
    }
  }

  // 将同一处病灶样外形的分叶、根部和周围辐射状褶皱融入一张曲面。
  // 在周向使用最短弧长，跨缝的隆起也保持连续。
  const sites = [];
  function site(angle, z, radius, type) {
    const center = (angle+tau)%tau;
    sites.push({angle:center,z,type,radius});
    const aspect = between(.72,1.22);
    const theta = between(-1,1), cs = Math.cos(theta), sn = Math.sin(theta);
    const lobes = [], phase = rand()*tau;
    const size = type === "cluster" ? 8 : 3;
    for (let i=0; i<size; i++) {
      const turn = (i+rand())*tau/size;
      const r = between(.23,.81);
      lobes.push({
        x:Math.cos(turn)*r,y:Math.sin(turn)*r,
        w:between(.22,.43),h:between(.20,.46),height:between(.045,.162)
      });
    }
    const span = Math.ceil(radius*2.5/step);
    const midX = Math.round(center/step), midY = Math.round((z-start)/step);
    for (let j=Math.max(0,midY-span); j<=Math.min(rows-1,midY+span); j++) {
      for (let ix=midX-span; ix<=midX+span; ix++) {
        const k = j*columns+(ix+columns)%columns;
        const dx = (ix*step-center)/radius, dy = (j*step+start-z)/radius;
        const u = dx*cs+dy*sn, v = (dy*cs-dx*sn)/aspect;
        const rough = noise(3*u+15,3*v+phase,32);
        const micro = noise(9*u+16,9*v+phase,32);
        const x = u + .06*rough, y = v+.085*noise(u*2+14,v*2+47,32);
        const angle = Math.atan2(y,x);
        const d = Math.sqrt(x*x+y*y)*(1+.078*Math.sin(3*angle+phase) + .041*rough);
        if (d >= 1.85) continue;
        const rim = smooth((1.85-d)*1.75)*smooth((d-.58)*2.9);
        const rays = 6 + Math.floor(phase*.72);
        const convergence = Math.cos(rays*angle+phase+.76*d+rough);
        const cap = smooth((1.23-d)/.56);
        const root = smooth((1.61-d)/.81);
        let height, blush = 0, pale = 0;
        if (type === "pit") {
          const bank = Math.exp(-((d-.73)**2)/.059);
          height = .124*bank - .070*smooth((.72-d)*2.2) + .029*rough + .015*micro;
          pale = smooth((.69-d)*3.55)*(.59+.22*micro+.18*rough);
          blush = .8*bank;
        } else {
          let bump = 0;
          for (const l of lobes) {
            const m = ((x-l.x)/l.w)**2 + ((y-l.y)/l.h)**2;
            const peak = l.height*smooth(1.05-m*.76);
            bump = (bump+peak+Math.sqrt((bump-peak)**2+.00023))*.5;
          }
          const clustered = type === "cluster";
          const dome = Math.sqrt(Math.max(0,1-d*d*.93));
          height = (.086+.18*dome)*cap + (clustered ? 1.15 : .38)*bump +
                   cap*(.025*rough + (clustered ? .024 : .006)*micro);
          if (!clustered) height *= .80;
          blush = cap*(clustered ? .79 : .43) + (.22*rough+.1*micro)*root;
        }
        const pull = rim*(.047*convergence+.021*rough-.039);
        // 褶皱在根部聚拢，进入顶面后逐渐展平。
        const target = (base[k] - .97 + height)*root + pull;
        growth[k] = root>footprint[k] ? target : growth[k]+pull;
        footprint[k] = Math.max(footprint[k],root);
        region[k*4+1] = Math.max(region[k*4+1],Math.round(255*clamp(blush)));
        region[k*4+3] = Math.max(region[k*4+3],Math.round(255*clamp(pale)));
      }
    }
  }
  const facing = rand()*tau;
  site(facing,between(4.16,4.56),between(.37,.52),"cluster");
  // 编号决定每种外形的数量和落点。大结构之间留出空隙，避免相互截断。
  const extra = Math.floor(between(3,7));
  for (let n=0; n<extra; n++) {
    const type = n === 0 ? "pit" : n === 1 ? "dome" :
                 rand() < .43 ? "cluster" : rand() < .5 ? "pit" : "dome";
    const radius = between(.22,.47);
    for (let attempt=0; attempt<25; attempt++) {
      const angle = rand()*tau, z = between(1.05,7.05);
      if (sites.some(s => {
        const arc = Math.abs(s.angle-angle);
        return Math.hypot(Math.min(arc,tau-arc),s.z-z)<1.68*(radius+s.radius);
      })) continue;
      site(angle,z,radius,type);
      break;
    }
  }

  // 少量卫星结节散落在部分隆起附近。独立叠加，保留褶皱在它们之间的走向。
  for (const s of sites) {
    if (s.type!=="cluster" && rand()<.78) continue;
    const direction = rand()*tau, number = Math.floor(between(3,9));
    for (let n=0; n<number; n++) {
      const angle = direction+between(-.9,.9), spread = between(1.12,1.87)*s.radius;
      const cx = (s.angle+Math.cos(angle)*spread)/step, cy = (s.z-start+Math.sin(angle)*spread)/step;
      const radius = between(4.2,11.4), width = radius*between(.68,1.26);
      for (let y=Math.floor(cy-radius); y<=cy+radius; y++) {
        for (let x=Math.floor(cx-width); x<=cx+width; x++) {
          const k = y*columns + (x+columns)%columns;
          const dome = smooth(1-((x-cx)/width)**2-((y-cy)/radius)**2);
          growth[k] += dome * .0068*radius;
          region[k*4+1] = Math.max(region[k*4+1],Math.round(145*dome));
        }
      }
    }
  }

  // 生成方向缓慢变化、分叉后逐渐变细的皮下脉络。
  function branch(x,y,angle,length,width,depth) {
    const steps = Math.ceil(length*1.5);
    let drift = between(-.032,.032);
    for (let i=0; i<steps; i++) {
      const t = i/steps;
      drift = drift*.90 + between(-.015,.015);
      angle += drift + between(-.055,.055);
      x += Math.cos(angle)*.67;
      y += Math.sin(angle)*.67;
      const r = width*(1-.6*t);
      const strength = Math.min(1,r*1.6) * (1-.38*t)*smooth(8*(1-t));
      for (let b=Math.round(y)-3; b<=Math.round(y)+3; b++) {
        if (b<0 || b>=rows) continue;
        for (let a=Math.round(x)-3; a<=Math.round(x)+3; a++) {
          const k = 4*(b*columns+(a+columns)%columns)+2;
          const ink = strength*Math.exp(-((a-x)**2+(b-y)**2)/(.54+r*r));
          region[k] = Math.max(region[k],Math.round(ink*255));
        }
      }
      if (depth && (i === Math.floor(steps*.34) || i === Math.floor(steps*.69))) {
        branch(x,y,angle+(i<steps*.5 ? 1 : -1)*between(.5,1.22),
               length*between(.4,.7),r*.83,depth-1);
      }
    }
  }
  for (let i=0; i<57; i++)
    branch(rand()*columns,rand()*rows,rand()*tau,between(38,108),between(.68,1.34),3);
  for (const s of sites) {
    const t = rand()*tau, x = s.angle/step, y = (s.z-start)/step;
    branch(x-57*Math.cos(t),y-57*Math.sin(t),t,69,1.12,3);
    if (s.type==="cluster") branch(x-18,y-38,between(1.02,1.66),54,1.18,3);
  }

  function compose({network,pleats,bulbs,variation,mass}) {
    const shape = field();
    const total = network+pleats+bulbs;
    for (let k=0; k<count; k++) {
      const n = network*domains[0][k], p = pleats*domains[1][k], b = bulbs*domains[2][k];
      const even = (network*shapes[0][k]+pleats*shapes[1][k]+bulbs*shapes[2][k])/(total||1);
      const local = (n*samples[0][k]+p*samples[1][k]+b*samples[2][k])/(n+p+b||1);
      const patch = contours[k] + (total ? .21+(local-.21)*scale[k] : 0);
      const h = even + (patch-even)*variation;
      const displaced = h*(1-mass*footprint[k]) + mass*growth[k];
      // 平滑限制最大凸起，在起伏和收缩都开到最大时仍为镜头留出通道。
      const limit = (base[k]-.345)/1.30, gap = limit-displaced;
      shape[k] = .5*(limit + displaced - Math.sqrt(gap*gap+.002));
    }
    return shape;
  }
  return {compose,region,sites};
}
