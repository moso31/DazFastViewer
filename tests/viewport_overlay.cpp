#include "viewport/window.h"
#include "viewport/overlay.h"
#include "viewport/display.h"
#include "editor/group_transforms.h"
#include "editor/navigation_shaders.h"
#include "runtime/conform.h"
#include "util/half.h"
#include <QImage>
#include <filesystem>
#include <iostream>
using namespace dfv;
static void check(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}
static ir::Mesh plane(float left,float right){ir::Mesh m;m.positions={{left,0,-.5f},{right,0,-.5f},{right,0,.5f},{left,0,.5f}};m.triangles={{{0,1,2},0},{{0,2,3},0}};return m;}
int main(){
  try{
    std::filesystem::create_directories("artifacts/experience-feedback/overlay");Window window(400,240,false,nullptr,GetSystemMetrics(SM_CMONITORS)>1?2:0);window.automated_pointer=true;window.present_context.activate();
    glViewport(0,0,400,240);glDrawBuffer(GL_BACK);GLint bits=0;glGetIntegerv(GL_STENCIL_BITS,&bits);check(bits>=8,"选择遮罩缺少 stencil 缓冲");
    auto picture=[&](const char *name){
      if(auto error=glGetError())throw std::runtime_error(std::string(name)+" OpenGL "+std::to_string(error));
      QImage image(400,240,QImage::Format_RGBA8888);glReadPixels(0,0,400,240,GL_RGBA,GL_UNSIGNED_BYTE,image.bits());image=image.flipped(Qt::Vertical);image.save(QString("artifacts/experience-feedback/overlay/")+name+".png");return image;};
    CameraState camera;camera.target={0,0,0};camera.yaw=camera.pitch=0;camera.distance=3;
    {ir::Scene dense;auto mesh=plane(-1,-.1f);auto right=plane(.1f,1);
      mesh.positions.insert(mesh.positions.end(),right.positions.begin(),right.positions.end());mesh.triangles.resize(40002,mesh.triangles.front());
      mesh.triangles.back().vertices={4,5,6};mesh.triangles.back().material_slot=1;dense.meshes.push_back(std::move(mesh));dense.instances.resize(1);
      const std::vector<runtime::AttachmentPreview> attachments{{0,0,{}}};HoverOverlay cached;cached.update(dense,{},&attachments);
      cached.draw_pose(camera,400,240,{});const auto sampled=picture("sampled-attachment");
      check(sampled.pixelColor(250,130).red()<40&&cached.triangle_count(0)==40002&&cached.surface_count(0,1)==1,"代理采样或精确面计数有误");
      const std::vector<std::pair<size_t,size_t>> selection{{0,1}};cached.draw(camera,400,240,-1,-1,nullptr,&selection);
      check(picture("exact-attachment-surface").pixelColor(250,130).red()>45,"采样以外的材质三角面未高亮");cached.release();}
    {ir::Scene cache_scene;cache_scene.meshes={plane(-1,1)};cache_scene.instances.resize(1);cache_scene.instances[0].id="kept";HoverOverlay cache;cache.update(cache_scene,{});check(cache.geometry_builds()==1,"initial overlay cache not compiled");
      auto added=cache_scene.instances[0];added.id="added";cache_scene.instances.push_back(added);cache.update(cache_scene,{});check(cache.geometry_builds()==2,"append recompiled existing overlay");cache_scene.instances.erase(cache_scene.instances.begin());cache.update(cache_scene,{});check(cache.geometry_builds()==2,"delete recompiled surviving overlay");
      cache_scene.meshes[0].positions[0].z+=.1f;cache.update(cache_scene,{});check(cache.geometry_builds()==3,"changed geometry reused stale overlay");cache_scene.meshes[0].hidden_polygons={0};cache.update(cache_scene,{});check(cache.geometry_builds()==4&&cache.triangle_count(0)==0,"mask edit reused stale overlay");cache.release();cache.update(cache_scene,{});check(cache.geometry_builds()==5,"released overlay reused deleted GL handles");cache.release();}
    ir::Scene scene;scene.meshes={plane(-1,-.1f),plane(.1f,1)};scene.instances.resize(2);scene.instances[1].mesh=1;
    scene.materials.resize(2);scene.materials[0].base_color={.8f,.05f,.04f};scene.materials[1].base_color={.1f,.7f,.05f};
    scene.instances[0].materials={0};scene.instances[1].materials={1};
    HoverOverlay overlay;overlay.update(scene,{});overlay.draw_pose(camera,400,240,{},scene.meshes[0],{},{0},0);
    auto colors=picture("all-proxies");check(colors.pixelColor(150,120).red()>colors.pixelColor(150,120).green()+40&&
      colors.pixelColor(250,120).green()>colors.pixelColor(250,120).red()+40,"活动模型和背景的材质颜色丢失");
    {
      // 用相反的贴图颜色验证两种绘制方式确实都读取了导航材质。
      auto add_shader=[](GLuint program,GLenum type,const char *source){
        auto shader=glCreateShader(type);glShaderSource(shader,1,&source,nullptr);glCompileShader(shader);
        GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        if(!ok){char log[1024]{};glGetShaderInfoLog(shader,sizeof(log),nullptr,log);throw std::runtime_error(log);}
        glAttachShader(program,shader);glDeleteShader(shader);
      };
      auto link=[&](const char *vertex,const char *fragment){
        const GLuint p=glCreateProgram();
        add_shader(p,GL_VERTEX_SHADER,vertex);add_shader(p,GL_FRAGMENT_SHADER,fragment);
        glLinkProgram(p);GLint linked=0;glGetProgramiv(p,GL_LINK_STATUS,&linked);
        check(linked,"预览材质着色器链接失败");return p;
      };
      glDeleteProgram(link(editor::navigation::geometry_vertex,editor::navigation::geometry_fragment));
      const GLuint program=link(editor::navigation::preview_vertex,editor::navigation::preview_fragment);
      GLuint textures[2]{},buffer=0;glGenTextures(2,textures);glGenBuffers(1,&buffer);
      const float paints[]={1,1,1,1, 0,0,0,-1, 0,0,0,0, 1,1,0,0,
                            1,1,1,1, 0,0,1,-1, 0,0,0,0, 1,1,0,0};
      glBindBuffer(GL_TEXTURE_BUFFER,buffer);glBufferData(GL_TEXTURE_BUFFER,sizeof(paints),paints,GL_STATIC_DRAW);
      glBindTexture(GL_TEXTURE_BUFFER,textures[0]);glTexBuffer(GL_TEXTURE_BUFFER,GL_RGBA32F,buffer);
      const uint8_t rgb[]={255,0,0,255, 0,255,0,255};
      glBindTexture(GL_TEXTURE_2D_ARRAY,textures[1]);
      glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_RGBA8,1,1,2,0,GL_RGBA,GL_UNSIGNED_BYTE,rgb);
      glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
      const uint32_t palette[]={1,0};
      overlay.draw_pose(camera,400,240,{program,textures[1],textures[0],palette},scene.meshes[0],{},{0},0);
      const auto painted=picture("painted-proxies");
      check(painted.pixelColor(150,120).green()>100&&painted.pixelColor(250,120).red()>100,"预览未复用活动模型或背景贴图");
      // 前片先提交，后片仍须透过前片可见。独立曲线用局部槽 0 指向全局材质 1。
      ir::Scene layers;layers.materials.resize(2);layers.materials[0].opacity=.5f;
      layers.meshes={plane(-1,1),plane(-1,1),{}};
      auto &strands=layers.meshes.back();
      strands.positions={{0,-.2f,-.45f},{0,-.2f,.45f}};strands.curves={{{0,1},0}};
      layers.instances.resize(3);
      for(int i=0;i<3;++i){layers.instances[i].mesh=i;layers.instances[i].materials={i?1u:0u};}
      layers.instances[0].transform.value[7]=-.1f;
      const auto merged=editor::group_proxy(layers,{0,2},{});
      check(merged.curves.size()==1&&merged.curves.front().material_slot==1,"合并发丝后材质槽错误");
      const float half=.5f;
      glBindBuffer(GL_TEXTURE_BUFFER,buffer);glBufferSubData(GL_TEXTURE_BUFFER,19*sizeof(float),sizeof(float),&half);
      HoverOverlay preview;preview.update(layers,{});
      auto verify=[&](const QImage &frame){
        const auto c=frame.pixelColor(155,120);
        check(c.red()>65&&c.green()>65&&std::abs(c.red()-c.green())<15,"半透明前片遮住了后片");
        bool visible=false;
        for(int x=198;x<=202;++x){
          const auto pixel=frame.pixelColor(x,120);
          visible|=pixel.red()>145&&pixel.green()<25;
        }
        check(visible,"纯发丝代理消失或颜色错误");
      };
      preview.draw_pose(camera,400,240,{program,textures[1],textures[0],palette});
      verify(picture("transparent-strands"));
      preview.draw_pose(camera,400,240,{program,textures[1],textures[0],palette},merged,{},{0,2});
      verify(picture("transparent-moving-strands"));preview.release();
      glDeleteProgram(program);glDeleteTextures(2,textures);glDeleteBuffers(1,&buffer);
    }
    const auto family=editor::group_proxy(scene,{0,1},{});
    overlay.draw_pose(camera,400,240,{},family,ir::Transform::translate({.4f,0,0}),{0,1});
    const auto moved=picture("moving-character-and-clothing");
    check(moved.pixelColor(180,120).red()>40&&moved.pixelColor(280,120).green()>40,"角色整体拖动没有同时绘制衣物材质");
    check(moved.pixelColor(120,120).red()<40&&moved.pixelColor(235,120).red()<40,"整体拖动仍残留原位置的角色或衣物");
    scene.instances[0].materials.clear();scene.materials.resize(1);scene.materials[0].cloud.emplace();scene.instances[1].materials={0};overlay.update(scene,{});overlay.draw_pose(camera,400,240,{});
    auto volume=picture("cloud-no-solid-proxy");check(volume.pixelColor(150,120).red()>40&&volume.pixelColor(250,120).red()<40,"云层边界盒作为实心白模遮挡了视口");scene.instances[1].materials.clear();scene.materials.clear();
    scene.meshes={plane(-1,1)};scene.instances[1].mesh=0;overlay.update(scene,{});glClearColor(.2f,.2f,.2f,1);glClear(GL_COLOR_BUFFER_BIT);
    const std::vector<uint32_t> members{0,1};overlay.draw(camera,400,240,0,-1,&members);auto highlighted=picture("single-highlight");const auto yellow=highlighted.pixelColor(200,120);
    check(std::abs(yellow.red()-96)<=2&&std::abs(yellow.green()-89)<=2&&std::abs(yellow.blue()-58)<=2,"重叠表面重复叠加黄色标记");
    scene.instances[1].transform.value[7]=-.00002f;overlay.update(scene,{});glClear(GL_COLOR_BUFFER_BIT);overlay.draw(camera,400,240,0);
    const auto covered=picture("clothing-through-highlight").pixelColor(200,120);check(covered==yellow,"黄色选区没有透过紧贴身体的衣物显示");
    scene.instances[1].transform.value[7]=-.5f;overlay.update(scene,{});glClear(GL_COLOR_BUFFER_BIT);overlay.draw(camera,400,240,0);
    check(picture("occluder-through-highlight").pixelColor(200,120)==yellow,"有间距的遮挡物阻挡了黄色选区");
    runtime::JointRegions region;region.head=-1;region.detail={7,8};region.body={7,8};overlay.update(scene,{region});glClear(GL_COLOR_BUFFER_BIT);overlay.draw(camera,400,240,0,7);
    const auto part=picture("joint-through-highlight");check(part.pixelColor(230,140)==yellow&&part.pixelColor(170,100).red()==51,"穿透选区没有保持部位范围");
    region.surfaces={runtime::left_areola,runtime::right_areola};overlay.update(scene,{region});
    for(const int key:{runtime::left_areola,runtime::right_areola}){
      glClear(GL_COLOR_BUFFER_BIT);overlay.draw(camera,400,240,0,key);
      const bool left=key==runtime::left_areola;const auto mask=picture(left?"local-left":"local-right");
      check(mask.pixelColor(left?230:170,left?140:100)==yellow&&mask.pixelColor(left?170:230,left?100:140).red()==51&&
            overlay.triangle_count(0,key)==1&&overlay.triangle_count(0)==2&&overlay.surface_count(0,0)==2,
            "局部选区没有独立高亮或与材质槽冲突");
    }
    scene.meshes[0].triangles[1].material_slot=1;overlay.update(scene,{region});
    const std::vector<std::pair<size_t,size_t>> surfaces{{0,0},{1,0}};glClear(GL_COLOR_BUFFER_BIT);overlay.draw(camera,400,240,-1,-1,nullptr,&surfaces);
    const auto material=picture("material-through-highlight");check(material.pixelColor(230,140)==yellow&&material.pixelColor(170,100).red()==51&&overlay.surface_count(0,0)==1,"子材质遮罩范围错误或重复混色");
    const auto builds=overlay.geometry_builds();auto &mesh=scene.meshes[0];const auto original=mesh.positions;
    for(auto &p:mesh.positions)p.x+=2;ir::Delta moved_mesh;moved_mesh.meshes.push_back({0,mesh.positions});overlay.apply(scene,{region},moved_mesh);
    glClear(GL_COLOR_BUFFER_BIT);overlay.draw(camera,400,240,-1,-1,nullptr,&surfaces);
    check(overlay.geometry_builds()==builds&&picture("updated-material-mask").pixelColor(230,140).red()==51,"坐标更新重建拓扑或遮罩使用了旧顶点");
    mesh.positions=original;moved_mesh.meshes[0].positions=original;overlay.apply(scene,{region},moved_mesh);
    scene.instances[0].visible=false;overlay.update(scene,{});glClear(GL_COLOR_BUFFER_BIT);overlay.draw(camera,400,240,0,-1,&members);
    // 隐藏对象不参与遮罩；同时取消选择前方物体。
    glClear(GL_COLOR_BUFFER_BIT);const std::vector<uint32_t> hidden{0};overlay.draw(camera,400,240,0,-1,&hidden);
    check(picture("hidden-no-highlight").pixelColor(200,120).red()==51,"隐藏对象仍显示黄色选区");
    check(glGetError()==GL_NO_ERROR,"覆盖渲染存在 OpenGL 错误");overlay.release();window.present_context.deactivate();
    {
      Telemetry telemetry("artifacts/experience-feedback/reconstruction");std::atomic<uint64_t> epoch=1;std::atomic<int> samples=1;
      Display display(window,telemetry,epoch,samples,true);
      ccl::DisplayDriver::Params params;params.size={200,120};params.full_size=params.size;
      check(display.update_begin(params,200,120),"无法写入升采样检查帧");auto *pixels=display.map_texture_buffer();check(pixels!=nullptr,"无法映射检查缓冲");
      for(int y=0;y<120;++y)for(int x=0;x<200;++x){const float v=x<100?0.f:1.f;pixels[y*200+x]=ccl::float4_to_half4(ccl::make_float4(v,v,v,1));}
      display.unmap_texture_buffer();display.update_end();window.present_context.activate();glFinish();glViewport(0,0,400,240);
      display.set_reconstruction(Reconstruction::bilinear);display.draw(params);auto linear=picture("upscale-bilinear");
      display.set_reconstruction(Reconstruction::bicubic);display.draw(params);auto cubic=picture("upscale-bicubic");
      check(linear.pixelColor(199,120).red()>20&&linear.pixelColor(199,120).red()<230,"低分辨率仍显示为最近邻方块");
      check(cubic.pixelColor(199,120).red()<linear.pixelColor(199,120).red()&&cubic.pixelColor(200,120).red()>linear.pixelColor(200,120).red(),"双三次未产生较清晰的边缘");
      check(cubic.pixelColor(399,239).red()==255&&cubic.pixelColor(0,0).red()==0,"升采样采到了纹理填充区或亮边振铃");
      for(auto filter:{Reconstruction::bilinear,Reconstruction::bicubic}) {
        display.set_reconstruction(filter);display.set_sharpen(0);display.draw(params);const auto normal=picture("sharpen-upscale-off");
        display.set_sharpen(1);display.draw(params);const auto sharp=picture("sharpen-upscale-on");
        check(sharp.pixelColor(199,120).red()<normal.pixelColor(199,120).red()&&sharp.pixelColor(200,120).red()>normal.pixelColor(200,120).red(),"升采样锐化未增强边缘对比度");
        check(sharp.pixelColor(399,239).red()==255&&sharp.pixelColor(0,0).red()==0,"锐化采到了无效边界");
        display.set_sharpen(0);display.draw(params);check(picture("sharpen-upscale-restored")==normal,"关闭锐化没有精确恢复图像");
      }
      window.present_context.deactivate();params.size={400,240};params.full_size=params.size;
      check(display.update_begin(params,400,240),"无法写入原分辨率检查帧");pixels=display.map_texture_buffer();check(pixels!=nullptr,"无法映射锐化检查缓冲");
      for(int y=0;y<240;++y)for(int x=0;x<400;++x){const float v=x<198?.125f:x==198?.25f:x==199?.375f:x==200?.625f:x==201?.75f:.875f;pixels[y*400+x]=ccl::float4_to_half4(ccl::make_float4(v,v,v,1));}
      display.unmap_texture_buffer();display.update_end();window.present_context.activate();glFinish();
      display.set_sharpen(0);display.draw(params);const auto normal=picture("sharpen-native-off");
      display.set_sharpen(.5f);display.draw(params);const auto medium=picture("sharpen-native-50");
      display.set_sharpen(1);display.draw(params);const auto sharp=picture("sharpen-native-100");
      check(normal.pixelColor(199,120).red()>medium.pixelColor(199,120).red()&&medium.pixelColor(199,120).red()>sharp.pixelColor(199,120).red(),"原分辨率锐化强度没有逐级生效");
      check(sharp.pixelColor(0,0)==normal.pixelColor(0,0)&&sharp.pixelColor(399,239)==normal.pixelColor(399,239),"锐化改变了平坦区域或图像边界");
      display.set_sharpen(10);display.draw(params);const auto maximum=picture("sharpen-native-strength-10");
      check(maximum.pixelColor(199,120).red()<sharp.pixelColor(199,120).red()&&maximum.pixelColor(200,120).red()>sharp.pixelColor(200,120).red(),"扩大强度没有超过原 100% 的锐化效果");
      check(maximum.pixelColor(0,0)==normal.pixelColor(0,0)&&maximum.pixelColor(399,239)==normal.pixelColor(399,239),"最大强度破坏了平坦区域或边界");
      display.set_sharpen(0);display.draw(params);check(picture("sharpen-native-restored")==normal,"原分辨率关闭锐化没有精确恢复");
      window.present_context.deactivate();check(display.update_begin(params,400,240),"无法写入高强度检查帧");pixels=display.map_texture_buffer();check(pixels!=nullptr,"无法映射高强度缓冲");
      for(int y=0;y<240;++y)for(int x=0;x<400;++x){const float v=x<198?.1f:x==198?.2f:x==199?.4f:x==200?.61f:x==201?.8f:.9f;pixels[y*400+x]=ccl::float4_to_half4(ccl::make_float4(v,v,v,1));}
      display.unmap_texture_buffer();display.update_end();window.present_context.activate();glFinish();
      display.set_sharpen(10);display.draw(params);const auto ten=picture("sharpen-range-10");
      display.set_sharpen(20);display.draw(params);const auto twenty=picture("sharpen-range-20");
      check(twenty.pixelColor(199,120).red()<ten.pixelColor(199,120).red()&&twenty.pixelColor(200,120).red()>ten.pixelColor(200,120).red(),"GPU 强度仍被截断在 10.00");
      check(twenty.pixelColor(0,0)==ten.pixelColor(0,0)&&twenty.pixelColor(399,239)==ten.pixelColor(399,239),"20.00 强度破坏了平坦区域或边界");
      check(glGetError()==GL_NO_ERROR&&!display.failed(),"升采样着色器失败");display.release_present_resources();window.present_context.deactivate();
    }
    std::cout<<"副屏 OpenGL：全场景代理、单次黄色合成、选区穿透衣物及部位范围、双线性/双三次升采样 PASS\n";return 0;
  }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
}
