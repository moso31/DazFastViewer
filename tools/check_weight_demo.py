"""用本机 Chrome 离线检查重量面片 demo，并生成实际浏览器截图。"""
import argparse
import html
import json
from pathlib import Path
import re
import subprocess
import tempfile

CHECK = r"""
<script>
requestAnimationFrame(()=>setTimeout(()=>{
  const checks=[];
  try {
    const demo=window.weightDemo;if(!demo)throw Error(document.body.dataset.error||'预览尚未就绪');
    const original=JSON.stringify(demo.data),buttons=[...document.querySelectorAll('[data-part]')];
    if(buttons.length!==14)throw Error('不是 13 个部位按钮加全部面组');
    for(const button of buttons){button.click();const index=Number(button.dataset.part),state=demo.state();
      const expected=index<0?demo.data.faces.length:demo.data.parts[index].triangles;
      if(state.part!==index||state.selectedFaces!==expected||!state.depthTest||state.glError)throw Error('部位按钮或深度缓冲错误 '+index);
      if(index>=0){const p=demo.data.parts[index];const groups=p.groups.map(g=>g.id).sort((a,b)=>a-b);
        if(JSON.stringify(groups)!==JSON.stringify(state.coloredGroups.sort((a,b)=>a-b)))throw Error('彩色面组错误 '+index);
        if(p.groups.reduce((a,g)=>a+g.triangles,0)!==expected||p.caps.length!==p.cap_triangles)throw Error('图例或封口计数不一致 '+index);
      }
      checks.push({part:index,label:button.firstChild.textContent,triangles:expected,passed:true});
    }
    demo.select(12);document.getElementById('isolate').click();document.getElementById('wire').click();document.getElementById('caps').click();
    const canvas=document.getElementById('view');canvas.blur();const before=demo.state().zoom;
    canvas.dispatchEvent(new WheelEvent('wheel',{deltaY:-100,cancelable:true}));if(demo.state().zoom!==before)throw Error('未点击视图时滚轮修改了缩放');
    canvas.dispatchEvent(new PointerEvent('pointerdown',{pointerId:1,clientX:200,clientY:200,button:0}));
    canvas.dispatchEvent(new WheelEvent('wheel',{deltaY:-100,cancelable:true}));if(demo.state().zoom<=before)throw Error('点击视图后滚轮未缩放');
    canvas.dispatchEvent(new PointerEvent('pointerup',{pointerId:1}));
    const pixels=demo.pixels();let bright=0;for(let i=0;i<pixels.length;i+=4)if(Math.max(pixels[i],pixels[i+1],pixels[i+2])>100)bright++;
    if(bright<100)throw Error('实际 WebGL 画面没有可见面片');
    if(JSON.stringify(demo.data)!==original)throw Error('检查操作修改了测量数据');
    const out=document.createElement('pre');out.id='qa-results';out.textContent=JSON.stringify({passed:true,checks,visiblePixels:bright,depthTest:demo.state().depthTest});document.body.append(out);
  }catch(e){const out=document.createElement('pre');out.id='qa-results';out.textContent=JSON.stringify({passed:false,error:String(e),checks});document.body.append(out);}
},150));
</script>
"""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('page', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--refresh', action='store_true', help='使用当前页面模板刷新已导出 demo，保留原测量数据')
    args = parser.parse_args()
    page = args.page.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    if args.refresh:
        original = page.read_text(encoding='utf-8')
        data = re.search(r'<script id="weight-data" type="application/json">(.*?)</script>', original, re.S)
        if not data:
            raise RuntimeError('demo 中缺少测量数据')
        template = Path(__file__).resolve().parents[1] / 'src/editor/weight_inspection_page.inl'
        blocks = re.findall(r'R"DFV_WEIGHT\((.*?)\)DFV_WEIGHT"', template.read_text(encoding='utf-8'), re.S)
        if not blocks:
            raise RuntimeError('没有找到完整页面模板')
        page.write_text(''.join(blocks).replace('@@DATA@@', data.group(1)), encoding='utf-8')
    browser = Path('C:/Program Files/Google/Chrome/Application/chrome.exe')
    if not browser.is_file():
        browser = Path('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe')
    profile = tempfile.mkdtemp(prefix='browser-', dir=output)
    base = [str(browser), '--headless=new', '--no-first-run', '--no-default-browser-check',
            '--disable-background-networking', '--disable-component-update', '--use-angle=swiftshader',
            '--enable-unsafe-swiftshader', '--hide-scrollbars', '--force-device-scale-factor=1',
            '--window-size=1500,1120', '--virtual-time-budget=5000',
            '--run-all-compositor-stages-before-draw', '--user-data-dir=' + profile]

    def run(name, flags, url):
        result = subprocess.run(base + flags + [url], capture_output=True, timeout=60,
                                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        (output / (name + '.stderr.log')).write_bytes(result.stderr)
        if result.returncode:
            raise RuntimeError(f'浏览器退出 {result.returncode}，见 {name}.stderr.log')
        return result.stdout.decode('utf-8', errors='replace')

    qa = output / 'browser-check.html'
    qa.write_text(page.read_text(encoding='utf-8').replace('</body>', CHECK + '</body>'), encoding='utf-8')
    dom = run('check', ['--dump-dom'], qa.as_uri())
    match = re.search(r'<pre id="qa-results">(.*?)</pre>', dom, re.S)
    if not match:
        (output / 'failed-dom.html').write_text(dom, encoding='utf-8')
        raise RuntimeError('浏览器没有返回检查结果，见 failed-dom.html')
    report = json.loads(html.unescape(match.group(1)))
    (output / 'browser-check.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    if not report['passed']:
        raise RuntimeError(report.get('error', '浏览器检查失败'))
    for name, query in [('full-body', ''), ('hand', 'part=0&wire=1'), ('thumb', 'part=8&wire=1'),
                        ('pinky', 'part=12&isolate=1&wire=1'),
                        ('forearm-caps', 'part=1&isolate=1&caps=1&view=back')]:
        run(name, ['--screenshot=' + str(output / (name + '.png'))], page.as_uri() + '#' + query)
    print(f'PASS：14 个按钮、分色范围、深度缓冲、封口、滚轮选择；截图位于 {output}')


if __name__ == '__main__':
    main()
