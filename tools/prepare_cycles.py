"""从固定 Git 对象生成独立 Cycles 构建树，不改动用户 checkout。"""
from pathlib import Path
import argparse
import hashlib
import io
import json
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "tools/dependencies.lock.json").read_text(encoding="utf-8"))
STANDALONE = LOCK["git"]["cycles"]["revision"]
BLENDER = LOCK["git"]["blender"]["revision"]


def git(repo, *args):
    return subprocess.check_output(["git", "-C", str(repo), *args])


def write_changed(path, data):
    if isinstance(data, str):
        data = data.encode("utf-8")
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blender", default=str(ROOT / ".deps/sources/blender"))
    parser.add_argument("--standalone", default=str(ROOT / ".deps/sources/cycles"))
    parser.add_argument("--output", default=str(ROOT / ".deps/cycles"))
    args = parser.parse_args()
    destination = Path(args.output).resolve()
    if not destination.is_relative_to(ROOT / ".deps"):
        raise SystemExit("生成目录必须位于项目 .deps 内")
    for repo, commit in [(args.blender, BLENDER), (args.standalone, STANDALONE)]:
        git(repo, "cat-file", "-e", commit + "^{commit}")
    archive = git(args.standalone, "archive", STANDALONE)
    files = {}
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        for item in tar.getmembers():
            if not item.isfile():
                continue
            target = (destination / item.name).resolve()
            if not target.is_relative_to(destination):
                raise SystemExit("不安全的归档路径")
            files[item.name] = tar.extractfile(item).read()

    differences = json.loads((ROOT / "specs/001-cycles-static-camera/evidence/source-differences.json").read_text())
    adopted = []
    for row in differences["files"]:
        if row["category"] not in ("blender_patch_change", "requires_merge_review"):
            continue
        path = row["path"]
        data = git(args.blender, "show", BLENDER + ":intern/cycles/" + path)
        if row["blender_v5_2_2_spdx"] not in ("Apache-2.0", "BSD-3-Clause"):
            raise SystemExit("未审核的来源许可: " + path)
        files["src/" + path] = data
        adopted.append({"path": path, "sha256": hashlib.sha256(data).hexdigest(), "license": row["blender_v5_2_2_spdx"]})

    def replace(path, before, after):
        original = files[path].decode("utf-8").replace("\r\n", "\n")
        if original.count(before) != 1:
            raise RuntimeError("补丁定位不唯一: " + path)
        files[path] = original.replace(before, after).encode("utf-8")

    # 网页夜空作为单个 CPU/CUDA SVM 节点执行，避免把 27 邻域循环展开成数千个图节点。
    # NVCC 的 Windows 主机预处理仍可能按系统代码页读取头文件；生成副本将中文注释
    # 转成 ASCII 转义，仓库原文件保留 UTF-8，避免非 ASCII 行末吞掉下一行代码。
    files["src/kernel/svm/dfv_night_sky_model.h"] = (ROOT / "src/cycles/night_sky_model.h").read_text(encoding="utf-8").encode("ascii", "backslashreplace")
    files["src/kernel/svm/dfv_night_sky.h"] = (ROOT / "src/cycles/night_sky_kernel.h").read_text(encoding="utf-8").encode("ascii", "backslashreplace")
    replace("src/kernel/CMakeLists.txt", "set(SRC_KERNEL_SVM_HEADERS", "set(SRC_KERNEL_SVM_HEADERS\n  svm/dfv_night_sky_model.h\n  svm/dfv_night_sky.h")
    replace("src/kernel/svm/node_types_template.h", "SHADER_NODE_TYPE(NODE_TEX_NOISE)", "SHADER_NODE_TYPE(NODE_TEX_NOISE)\nSHADER_NODE_TYPE(NODE_DFV_NIGHT_SKY)")
    replace("src/kernel/svm/node_types.h", "/* NODE_TEX_NOISE */", """struct SVMNodeDfvNightSky {
  int quality;
  float contrast;
  float density;
  SVMStackOffset vector;
  SVMStackOffset galaxy_offset;
  SVMStackOffset stars_offset;
  uint8_t _pad;
};
static_assert(alignof(SVMNodeDfvNightSky) <= alignof(uint));
static_assert(sizeof(SVMNodeDfvNightSky) % sizeof(uint) == 0);

/* NODE_TEX_NOISE */""")
    replace("src/kernel/svm/svm.h", '#include "kernel/svm/noisetex.h"', '#include "kernel/svm/noisetex.h"\n#include "kernel/svm/dfv_night_sky.h"')
    replace("src/kernel/svm/svm.h", "      SVM_CASE(NODE_TEX_NOISE)", """      SVM_CASE(NODE_DFV_NIGHT_SKY)
      svm_node_dfv_night_sky(stack, svm_node_get<SVMNodeDfvNightSky>(kg, &offset));
      break;
      SVM_CASE(NODE_TEX_NOISE)""")
    replace("src/scene/shader_nodes.h", "class NoiseTextureNode : public TextureNode {", """class DfvNightSkyNode : public ShaderNode {
 public:
  SHADER_NODE_CLASS(DfvNightSkyNode)
  NODE_SOCKET_API(float3, vector)
  NODE_SOCKET_API(int, quality)
  NODE_SOCKET_API(float, contrast)
  NODE_SOCKET_API(float, density)
};

class NoiseTextureNode : public TextureNode {""")
    replace("src/scene/shader_nodes.cpp", "NODE_DEFINE(NoiseTextureNode)", (ROOT / "src/cycles/night_sky_node.inl").read_text(encoding="utf-8") + "\nNODE_DEFINE(NoiseTextureNode)")

    replace("src/cmake/external_libs.cmake",
            'set(_cycles_lib_dir "${CMAKE_CURRENT_SOURCE_DIR}/lib/${_cycles_lib_platform}")',
            'set(_cycles_lib_dir "${DFV_LIB_DIR}")')
    # 项目自有目标定义替代完整 Blender 依赖集合；关闭未使用的功能。
    replace("CMakeLists.txt", "include(dependency_targets)", 'include("${DFV_ROOT}/cmake/dependency_targets.cmake")')
    # The pinned Cycles still uses FindCUDA; keep its legacy discovery policy
    # explicitly, while the parent project uses current CMake/VS generators.
    replace("CMakeLists.txt", "cmake_minimum_required(VERSION 3.10)",
            "cmake_minimum_required(VERSION 3.10)\nif(POLICY CMP0146)\n  cmake_policy(SET CMP0146 OLD)\nendif()")
    replace("src/app/CMakeLists.txt", "# Application build targets", '# Application build targets\ninclude("${DFV_ROOT}/cmake/bench.cmake")')
    # CTest must work immediately after building, without a separate upstream install.
    replace("src/app/CMakeLists.txt", "COMMAND ${app_install_dir}/$<TARGET_FILE_NAME:cycles> --version",
            "COMMAND $<TARGET_FILE:cycles> --version")
    replace("src/util/CMakeLists.txt", "PRIVATE bf::dependencies::openexr", "PRIVATE bf::dependencies::openexr\n  PRIVATE fmt::fmt")
    # DISPLACE_BOTH evaluates surface gradients in object space. Displacement
    # outputs are world-space vectors, so projecting them onto a world normal
    # would apply the object scale twice. Convert both sides of the dot product;
    # keep the Bump node's normal input in world space as its kernel expects.
    replace("src/scene/shader_graph.cpp", '''  connect(geom->output("Normal"), dot_center->input("Vector2"));
  connect(geom->output("Normal"), dot_dx->input("Vector2"));
  connect(geom->output("Normal"), dot_dy->input("Vector2"));''', '''  ShaderOutput *height_normal = geom->output("Normal");
  if (use_object_space) {
    auto to_object = [&](ShaderOutput *value, NodeVectorTransformType type) {
      VectorTransformNode *convert = create_node<VectorTransformNode>();
      convert->set_transform_type(type);
      convert->set_convert_from(NODE_VECTOR_TRANSFORM_CONVERT_SPACE_WORLD);
      convert->set_convert_to(NODE_VECTOR_TRANSFORM_CONVERT_SPACE_OBJECT);
      connect(value, convert->input("Vector"));
      return convert->output("Vector");
    };
    height_normal = to_object(height_normal, NODE_VECTOR_TRANSFORM_TYPE_NORMAL);
    out_center = to_object(out_center, NODE_VECTOR_TRANSFORM_TYPE_VECTOR);
    out_dx = to_object(out_dx, NODE_VECTOR_TRANSFORM_TYPE_VECTOR);
    out_dy = to_object(out_dy, NODE_VECTOR_TRANSFORM_TYPE_VECTOR);
  }
  connect(height_normal, dot_center->input("Vector2"));
  connect(height_normal, dot_dx->input("Vector2"));
  connect(height_normal, dot_dy->input("Vector2"));''')
    # 应用可限制静止视口的更新批次时长；0 保留上游调度，离线渲染不受影响。
    replace("src/device/device.h", "  thread_mutex image_info_mutex;",
            "  thread_mutex image_info_mutex;\n  size_t dfv_host_bytes() const { return map_host_used; }\n  size_t dfv_device_bytes() const { return device_mem_in_use; }")
    replace("src/session/session.h", "  bool use_profiling;", "  double dfv_update_interval = 0.0;\n  bool use_profiling;")
    replace("src/session/session.h", "threads == params.threads && use_profiling == params.use_profiling &&",
            "threads == params.threads && dfv_update_interval == params.dfv_update_interval && use_profiling == params.use_profiling &&")
    replace("src/integrator/render_scheduler.h", "  bool background_;", "  bool background_;\n  double dfv_update_interval_;")
    replace("src/integrator/render_scheduler.cpp", "      background_(params.background),", "      background_(params.background),\n      dfv_update_interval_(params.dfv_update_interval),")
    replace("src/integrator/render_scheduler.cpp", "  const double render_time = path_trace_time_.get_wall();",
            "  if (dfv_update_interval_ > 0.0) return dfv_update_interval_;\n  const double render_time = path_trace_time_.get_wall();")
    # 自适应模式在采样开始前决定是否呈现，需要计入即将执行的批次。
    # 否则上一帧刚呈现就跳过下一帧，慢采样会变成每两次才显示一次。
    replace("src/integrator/render_scheduler.h",
            "  bool work_need_update_display(const bool denoiser_delayed);",
            "  bool work_need_update_display(const bool denoiser_delayed, const int scheduled_samples = 0);")
    replace("src/integrator/render_scheduler.cpp",
            "  render_work.tile.write = done();\n\n  render_work.display.update = work_need_update_display(denoiser_delayed);",
            "  render_work.tile.write = done();\n\n  render_work.display.update = work_need_update_display(denoiser_delayed, render_work.path_trace.num_samples);")
    replace("src/integrator/render_scheduler.cpp",
            "bool RenderScheduler::work_need_update_display(const bool denoiser_delayed)",
            "bool RenderScheduler::work_need_update_display(const bool denoiser_delayed, const int scheduled_samples)")
    replace("src/integrator/render_scheduler.cpp",
            "  return (time_dt() - state_.last_display_update_time) > update_interval;",
            """  const double predicted_time = !background_ && dfv_update_interval_ > 0.0 ?
                                    scheduled_samples * path_trace_time_.get_last_sample_time() : 0.0;
  return (time_dt() - state_.last_display_update_time + predicted_time) >= update_interval;""")
    # 显式启用与已安装依赖一致的 C++20，避免独立上游残留 C++17 旗标。
    path = "src/cmake/configure_build.cmake"
    files[path] = files[path].replace(b"/std:c++17", b"/std:c++20")
    # MSBuild already controls project parallelism. /MP without a bound multiplies
    # the worker count and can exhaust RAM on laptops.
    files[path] = files[path].replace(b"/MP ", b"/MP1 ")
    # 在持有 Scene 锁时标记实际渲染工作的相机版本，防止旧结果冒充新输入。
    replace("src/session/session.h", "#include <functional>", "#include <functional>\n#include <atomic>")
    replace("src/session/session.h", "  Stats stats;", """  Stats stats;
  std::atomic<uint64_t> dfv_requested_epoch{0}, dfv_render_epoch{0};
  std::atomic<int> dfv_render_samples{0};
  std::function<void(const char *, uint64_t, double)> dfv_event;
""")
    replace("src/session/session.cpp", "  /* Update scene */\n  const bool reset_scene = update_scene(delayed_reset_.do_reset);", """  const double dfv_sync_start = time_dt();
  const bool reset_scene = update_scene(delayed_reset_.do_reset);
  if (dfv_event) dfv_event("scene_sync", dfv_requested_epoch.load(), (time_dt()-dfv_sync_start)*1000.0);
""")
    replace("src/session/session.cpp", "  const bool reset_scene = update_scene(delayed_reset_.do_reset);", """  if (dfv_event && scene->need_reset(false)) dfv_event("scene_data_dirty", dfv_requested_epoch.load(), 0.0);
  const bool reset_scene = update_scene(delayed_reset_.do_reset);""")
    replace("src/session/session.cpp", "      path_trace_->render(render_work);", """      const double dfv_render_start = time_dt();
      path_trace_->dfv_event = [this](const char *name, double ms) {
        if (dfv_event) dfv_event(name, dfv_render_epoch.load(), ms);
      };
      path_trace_->render(render_work);
      if (dfv_event) dfv_event("render_work_cpu", dfv_render_epoch.load(), (time_dt()-dfv_render_start)*1000.0);""")
    replace("src/session/session.cpp", "    scene->update_camera_resolution(progress, width, height);", """    scene->update_camera_resolution(progress, width, height);
    dfv_render_epoch.store(dfv_requested_epoch.load());
    dfv_render_samples.store(render_work.path_trace.start_sample + render_work.path_trace.num_samples);
""")
    # 独立呈现线程与渲染线程共享的两个状态必须是原子变量。
    for path in ("src/integrator/path_trace.h", "src/integrator/path_trace_display.h"):
        replace(path, "#pragma once", "#pragma once\n#include <atomic>")
    replace("src/integrator/path_trace.h", "  bool did_draw_after_reset_ = true;", "  std::atomic<bool> did_draw_after_reset_{true};")
    replace("src/integrator/path_trace_display.h", "    bool is_outdated = true;", "    std::atomic<bool> is_outdated{true};")
    replace("src/integrator/path_trace.cpp", "  did_draw_after_reset_ |= display_->draw();", "  if (display_->draw()) did_draw_after_reset_.store(true);")
    # 区分实际追踪、工作缓冲和显示上传，避免把整个 render_work 当成 GPU 光照时间。
    replace("src/integrator/path_trace.h", "  void render(const RenderWork &render_work);",
            "  void render(const RenderWork &render_work);\n  std::function<void(const char *, double)> dfv_event;")
    for call, name in (("render_init_kernel_execution()", "render_init"),
                       ("init_render_buffers(render_work)", "render_buffers"),
                       ("path_trace(render_work)", "path_trace"),
                       ("update_display(render_work)", "display_update")):
        replace("src/integrator/path_trace.cpp", f"  {call};",
                f'  {{ const double start = time_dt(); {call}; if (dfv_event) dfv_event("{name}", (time_dt()-start)*1000.0); }}')
    # Analytic atmosphere shares extinction across camera, reflection and light
    # paths while preserving cutout alpha. Keep this reproducible, not in .deps only.
    replace("src/scene/background.h", "  NODE_SOCKET_API(bool, use_shader)", """  NODE_SOCKET_API(bool, use_shader)
  NODE_SOCKET_API(float3, dfv_fog_extinction)
  NODE_SOCKET_API(float3, dfv_fog_color)
  NODE_SOCKET_API(float3, dfv_fog_distances)
  NODE_SOCKET_API(bool, dfv_fog_enabled)
  NODE_SOCKET_API(bool, dfv_fog_relative)
  NODE_SOCKET_API(float, dfv_fog_environment)
""")
    replace("src/scene/background.cpp", '  SOCKET_BOOLEAN(use_shader, "Use Shader", true);', '''  SOCKET_BOOLEAN(use_shader, "Use Shader", true);
  SOCKET_VECTOR(dfv_fog_extinction, "Fog Extinction", zero_float3());
  SOCKET_COLOR(dfv_fog_color, "Fog Color", one_float3());
  SOCKET_VECTOR(dfv_fog_distances, "Fog Distances", make_float3(0.0f, 0.0f, 1000.0f));
  SOCKET_BOOLEAN(dfv_fog_enabled, "Fog Enabled", false);
  SOCKET_BOOLEAN(dfv_fog_relative, "Fog Relative", true);
  SOCKET_FLOAT(dfv_fog_environment, "Fog Environment", 0.0f);''')
    replace("src/scene/background.cpp", "  kbackground->transparent = transparent;", """  kbackground->transparent = transparent;
  kbackground->dfv_fog_extinction = make_float4(dfv_fog_extinction, dfv_fog_enabled ? 1.0f : 0.0f);
  kbackground->dfv_fog_color = make_float4(dfv_fog_color, dfv_fog_relative ? 1.0f : 0.0f);
  kbackground->dfv_fog_settings = make_float4(dfv_fog_distances, dfv_fog_environment);""")
    replace("src/kernel/data_template.h", "KERNEL_STRUCT_BEGIN(KernelBackground, background)", """KERNEL_STRUCT_BEGIN(KernelBackground, background)
KERNEL_STRUCT_MEMBER(background, float4, dfv_fog_extinction)
KERNEL_STRUCT_MEMBER(background, float4, dfv_fog_color)
KERNEL_STRUCT_MEMBER(background, float4, dfv_fog_settings)""")
    files["src/kernel/integrator/dfv_matte_fog.h"] = (ROOT / "src/cycles/matte_fog_kernel.h").read_bytes()
    files["src/kernel/integrator/dfv_fog_column.h"] = (ROOT / "src/render_ir/fog_column.h").read_bytes()
    replace("src/kernel/CMakeLists.txt", "set(SRC_KERNEL_INTEGRATOR_HEADERS", "set(SRC_KERNEL_INTEGRATOR_HEADERS\n  integrator/dfv_matte_fog.h\n  integrator/dfv_fog_column.h")
    for path in ("src/kernel/integrator/shade_surface.h", "src/kernel/integrator/shade_background.h", "src/kernel/integrator/shade_light.h"):
        replace(path, "CCL_NAMESPACE_BEGIN", '#include "kernel/integrator/dfv_matte_fog.h"\n\nCCL_NAMESPACE_BEGIN')
    # 同轴头灯只依赖相机。复用 KernelCamera 的三个填充字，保持设备布局不变。
    replace("src/scene/camera.h", "  NODE_SOCKET_API(float, fov)",
            "  NODE_SOCKET_API(float, fov)\n  NODE_SOCKET_API(float3, dfv_headlamp)")
    replace("src/scene/camera.cpp", '  SOCKET_FLOAT(fov, "FOV", M_PI_4_F);',
            '  SOCKET_FLOAT(fov, "FOV", M_PI_4_F);\n  SOCKET_VECTOR(dfv_headlamp, "Camera Headlamp", zero_float3());')
    replace("src/kernel/types.h", "  int pad1;\n  int pad2;\n  int pad3;",
            "  float dfv_headlamp_gain;\n  float dfv_headlamp_outer;\n  float dfv_headlamp_inv_width;")
    replace("src/scene/camera.cpp", "  kcam->type = camera_type;", """  kcam->type = camera_type;
  kcam->dfv_headlamp_gain = dfv_headlamp.x;
  kcam->dfv_headlamp_outer = dfv_headlamp.y;
  kcam->dfv_headlamp_inv_width = dfv_headlamp.z;""")
    files["src/kernel/integrator/dfv_headlamp.h"] = (ROOT / "src/cycles/headlamp_kernel.h").read_text(encoding="utf-8").encode("ascii", "backslashreplace")
    replace("src/kernel/CMakeLists.txt", "set(SRC_KERNEL_INTEGRATOR_HEADERS", "set(SRC_KERNEL_INTEGRATOR_HEADERS\n  integrator/dfv_headlamp.h")
    replace("src/kernel/integrator/shade_surface.h", "CCL_NAMESPACE_BEGIN", '#include "kernel/integrator/dfv_headlamp.h"\n\nCCL_NAMESPACE_BEGIN')
    replace("src/kernel/integrator/shade_surface.h", "      /* Write emission. */", """      dfv_matte_fog_surface(kg, state, &sd, render_buffer);
      dfv_headlamp_surface(kg, state, &sd, render_buffer);
      /* Write emission. */""")
    replace("src/kernel/integrator/shade_background.h", "    /* Background MIS weights. */", """    L = dfv_matte_fog_background(kg, state, L, render_buffer);
    /* Background MIS weights. */""")
    # Attenuate each complete light connection before transparent hits can split it.
    replace("src/kernel/integrator/shade_surface.h", "  const Spectrum throughput = unlit_throughput * bsdf_spectrum;", """  const Spectrum throughput = unlit_throughput * bsdf_spectrum *
      dfv_fog_segment(kg, ray->P, ray->D, ray->tmax, ray->tmax == FLT_MAX, false);""")
    replace("src/kernel/integrator/shade_background.h", "    const float3 eval = shader_eval * light_eval.eval_fac;", """    const float3 eval = shader_eval * light_eval.eval_fac *
        dfv_fog_transmittance(kg, state, 0.0f, true);""")
    replace("src/kernel/integrator/shade_light.h", "  const float3 eval = shader_eval * light_eval.eval_fac;", """  const float3 eval = shader_eval * light_eval.eval_fac *
      dfv_fog_transmittance(kg, state, isect.t);""")
    # Reuse the illumination map (solid-angle weighted), independent of Draw
    # Dome and camera atmosphere. Constant worlds use adapter's value.
    replace("src/scene/light.cpp", "  const float map_average_radiance = cdf_total * M_PI_2_F;", """  const float map_average_radiance = cdf_total * M_PI_2_F;
  kbackground->dfv_fog_settings.w = map_average_radiance;""")
    from cycles_local_shadow import apply as apply_local_shadow
    apply_local_shadow(ROOT, files, replace)
    from cycles_navigation import apply as apply_navigation
    apply_navigation(replace)
    for name, data in files.items():
        write_changed(destination / name, data)
    manifest = {"standalone_commit": STANDALONE, "blender_commit": BLENDER, "adopted_files": adopted,
                "build_adaptations": ["explicit library root", "project dependency targets", "benchmark target", "fmt linkage", "C++20", "actual render epoch and scene sync telemetry", "render stage telemetry", "atomic cross-thread display state", "configurable viewport update interval", "GPU allocation and host mapping telemetry", "object-space displacement bump projection", "analytic shared surface and sky height atmosphere", "analytic camera headlamp", "procedural cellular night sky SVM node", "opt-in hierarchical local shadow queries with cached identity IAS"]}
    write_changed(destination / "dfv-source-manifest.json", json.dumps(manifest, indent=2) + "\n")
    print(f"Cycles 构建树已生成：{destination}；接入 {len(adopted)} 个 Blender 5.2.2 文件")


if __name__ == "__main__":
    main()
