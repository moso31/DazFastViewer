"use strict";

// 直接运行 node --test demos/organic-cavity/model.test.cjs，无需浏览器或第三方包。
const {test} = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const scripts = ["mixture.js","model.js"].map(file => fs.readFileSync(path.join(__dirname,file),"utf8"));
const engine = vm.compileFunction(scripts.join("\n") + "\nreturn CavityModel;")();
const options = {seed:8327,network:1,pleats:.83,bulbs:.71,variation:.92,mass:1};
const first = engine.create(options);
const variant = settings => engine.create({...options,...settings},false);
const same = (a,b) => Buffer.from(a.buffer).equals(Buffer.from(b.buffer));

test("重复输入布局编号时重现几何、局部组织颜色与黏丝", () => {
  const other = variant({seed:0});
  const restored = variant({});
  for (const key of ["mixed","region","links"]) {
    assert.ok(!same(first[key],other[key]),key);
    assert.ok(same(first[key],restored[key]),key);
  }
  assert.deepEqual(first.sites,restored.sites);
});

test("三个权重、分布差异与局部肿块各自能改变几何", () => {
  for (const key of ["network","pleats","bulbs","variation","mass"]) {
    const result = variant({[key]:0});
    assert.ok(!same(first.mixed,result.mixed),key);
    assert.deepEqual(first.sites,result.sites);
  }
});

test("极端参数下半径有限，环绕接缝的法线使用两侧采样", () => {
  const {columns,rows,step} = engine;
  for (const data of [first,variant({seed:999999,variation:1}),
                      variant({network:0,pleats:0,bulbs:0,mass:0,variation:0})]) {
    assert.ok(data.mixed.every(Number.isFinite));
    let minRadius = Infinity;
    for (let k=0; k<data.mixed.length; k+=4) {
      const r = first.wall[k] - 1.30*data.mixed[k];
      minRadius = Math.min(minRadius,r);
    }
    assert.ok(minRadius > .34);
    for (let j=0; j<rows; j++) {
      const k = j*columns*4;
      const slope = (data.mixed[k+4]-data.mixed[k+(columns-1)*4])/(2*step);
      assert.ok(Math.abs(data.mixed[k+1]-slope) < 1e-5);
    }
  }
});
