"""针对固定版本 Cycles 的 OptiX 交互预览补丁。"""


def apply(replace):
    # set_pause 只阻止下一轮。已确定要 reset 的视口允许立即通知当前工作退出，
    # 让 GPU 在下一批路径前让出队列。普通暂停（包括可取消的手柄预览）保持原行为。
    replace("src/session/session.h", "  void set_pause(bool pause);",
            "  void set_pause(bool pause);\n  bool dfv_interrupt_obsolete();")
    replace("src/session/session.cpp", "void Session::set_pause(bool pause)", """bool Session::dfv_interrupt_obsolete()
{
  return path_trace_ && path_trace_->dfv_interrupt_obsolete();
}

void Session::set_pause(bool pause)""")
    replace("src/integrator/path_trace.h", "  void cancel();",
            "  void cancel();\n  bool dfv_interrupt_obsolete();")
    replace("src/integrator/path_trace.h", "    bool is_rendering = false;",
            "    bool is_rendering = false;\n    bool dfv_interrupted = false;")
    replace("src/integrator/path_trace.cpp", "void PathTrace::cancel()", """bool PathTrace::dfv_interrupt_obsolete()
{
  const thread_scoped_lock lock(render_cancel_.mutex);
  if (!render_cancel_.is_rendering || render_cancel_.is_requested) {
    return false;
  }
  render_cancel_.dfv_interrupted = true;
  render_cancel_.is_requested = true;
  return true;
}

void PathTrace::cancel()""")
    # 同步取消接管时由 cancel() 自己清理标记，不能提前解除其等待条件。
    replace("src/integrator/path_trace.cpp",
            "  render_cancel_.is_requested = true;\n\n  while (render_cancel_.is_rendering)",
            "  render_cancel_.dfv_interrupted = false;\n  render_cancel_.is_requested = true;\n\n  while (render_cancel_.is_rendering)")
    replace("src/integrator/path_trace.cpp", "    render_cancel_.is_rendering = false;",
            """    render_cancel_.is_rendering = false;
    if (render_cancel_.dfv_interrupted) {
      render_cancel_.is_requested = false;
      render_cancel_.dfv_interrupted = false;
    }""")
    # 导航保留最近完成的 GAS。只在该 GAS 仍被视口引用时写入新分配，
    # 避免 Cycles 在另一条流上原地 refit 仍在使用的加速结构。
    replace("src/bvh/optix.h", '#  include "bvh/bvh.h"', '#  include "bvh/bvh.h"\n#  include <memory>')
    replace("src/bvh/optix.h", "unique_ptr<device_only_memory<char>> as_data;",
            "std::shared_ptr<device_only_memory<char>> as_data;")
    replace("src/device/optix/device_impl.h", "vector<unique_ptr<device_only_memory<char>>> delayed_free_bvh_memory;",
            "vector<std::shared_ptr<device_only_memory<char>>> delayed_free_bvh_memory;")
    replace("src/device/optix/device_impl.cpp", "  if (!bvh->params.top_level) bvh->dfv_revision = ++dfv_blas_revision;",
            """  if (!bvh->params.top_level) {
    bvh->dfv_revision = ++dfv_blas_revision;
    if (bvh->as_data.use_count() > 1) {
      bvh->as_data = std::make_shared<device_only_memory<char>>(this, "optix blas", false);
      operation = OPTIX_BUILD_OPERATION_BUILD;
    }
  }""")

    # 人群位于几何表尾部。变长时保留大型属性表的分配，以字节比较核实相同前缀。
    # 仍然遵守上游的重排和 modified 标记，修改、取消或分配失败后绝不跳过未上传的数据。
    replace("src/device/memory.h", "  size_t device_size;",
            "  size_t device_size;\n  bool dfv_attribute_table = false;\n  size_t dfv_unchanged = 0;")
    replace("src/device/memory.cpp", "void device_memory::host_and_device_free()\n{",
            "void device_memory::host_and_device_free()\n{\n  dfv_unchanged = 0;")
    for name in ("tri_shader", "tri_vindex", "tri_verts", "attributes_float", "attributes_float2", "attributes_float3",
                 "attributes_float4", "attributes_uchar4", "attributes_normal"):
        original = f"  dscene->{name}.free_if_need_realloc(force_free);"
        replace("src/scene/geometry.cpp", original,
                f"  if (force_free || !dscene->{name}.dfv_attribute_table) {{\n  {original}\n  }}")
    alloc = """    constexpr size_t bytes = sizeof(*data.data());
    constexpr size_t step = (2u << 20) / bytes;
    data.dfv_attribute_table = data.device->info.type == DEVICE_OPTIX && size >= 4 * step;
    const bool reuse = data.dfv_attribute_table && size <= data.size() && data.size() - size <= 2 * step;
    const size_t capacity = !data.dfv_attribute_table ? size :
                            reuse ? data.size() : ((size + step / 4 + step - 1) / step) * step;
    const bool allocate = capacity != data.size();
    data.alloc(capacity);
    if (allocate && capacity > size) {
      memset(data.data() + size, 0, (capacity - size) * bytes);
    }"""
    attr = "src/scene/geometry_attributes.cpp"
    replace(attr, "    data.alloc(size);", alloc)
    replace(attr, "    if (modified) {\n      for (size_t k = 0; k < attr_size; k++) {",
            """    bool write = modified;
    if (data.dfv_attribute_table && attr_size) {
      const size_t begin = offset * sizeof(T);
      write = begin >= data.dfv_unchanged ||
              memcmp(data.data() + offset, attr_data, attr_size * sizeof(T)) != 0;
      if (write) data.dfv_unchanged = std::min(data.dfv_unchanged, begin);
    }
    if (write) {
      for (size_t k = 0; k < attr_size; k++) {""")
    # 三角形索引和材质编号也会随人群换批。前者可直接比较，后者在打包时
    # 比较最终编号（含平滑着色位），避免全场景额外的临时副本。
    mesh = "src/scene/geometry_mesh.cpp"
    replace(mesh, "  if (tri_size != 0) {", """  if (!tri_size) {
    if (dscene->tri_shader.dfv_attribute_table) dscene->tri_shader.free();
    if (dscene->tri_vindex.dfv_attribute_table) dscene->tri_vindex.free();
  }
  if (tri_size != 0) {""")
    replace(mesh, """    uint *tri_shader = dscene->tri_shader.alloc(tri_size);
    packed_uint3 *tri_vindex = dscene->tri_vindex.alloc(tri_size);""",
            """    auto allocate_table = [](auto &data, size_t size) {
""" + "\n".join("  " + line for line in alloc.splitlines()) + """
      return data.data();
    };
    uint *tri_shader = allocate_table(dscene->tri_shader, tri_size);
    packed_uint3 *tri_vindex = allocate_table(dscene->tri_vindex, tri_size);""")
    replace(mesh, "          mesh->pack_triangles(&tri_vindex[mesh->prim_offset]);",
            """          auto &table = dscene->tri_vindex;
          const size_t begin = size_t(mesh->prim_offset) * sizeof(packed_uint3);
          const size_t bytes = size_t(mesh->num_triangles()) * sizeof(packed_uint3);
          static_assert(sizeof(packed_uint3) == 3 * sizeof(int));
          if (!table.dfv_attribute_table || begin >= table.dfv_unchanged ||
              (bytes && memcmp(&tri_vindex[mesh->prim_offset], mesh->get_triangles().data(), bytes))) {
            table.dfv_unchanged = std::min(table.dfv_unchanged, begin);
            mesh->pack_triangles(&tri_vindex[mesh->prim_offset]);
          }""")
    replace("src/scene/mesh.cpp", "    tri_shader[i] = shader_id;",
            """    auto &table = scene->dscene.tri_shader;
    const size_t offset = (size_t(prim_offset) + i) * sizeof(uint);
    if (offset < table.dfv_unchanged && tri_shader[i] != shader_id) {
      table.dfv_unchanged = offset;
    }
    tri_shader[i] = shader_id;""")
    # 真正改变了大面积属性时仍要复制。只在已接入交互视口的设备上分段，
    # 某帧正在提交时给高优先级流一次机会，绝不等待 UI 完成整帧。
    cuda = "src/device/cuda/device_impl.cpp"
    replace("src/device/cuda/device_impl.h", "#  include \"device/cuda/kernel.h\"",
            "#  include <atomic>\n#  include \"device/cuda/kernel.h\"")
    replace("src/device/cuda/device_impl.h", "  CUcontext cuContext;",
            """  CUcontext cuContext;
  std::atomic<bool> dfv_preview_active{false}, dfv_preview_submitting{false};
  size_t dfv_preview_free = SIZE_MAX;
  int dfv_preview_divisor = 0;""")
    # 仅在共享视口首次分配路径状态时考虑可用显存。为后续微观细分和换批预留空间，
    # 不在拖动时重分配，不改变离线渲染、用户指定的并行度或最终采样数。
    replace("src/device/cuda/queue.cpp", '  if (factor_str) {',
            """  if (!factor_str && cuda_device_->dfv_preview_active.load(std::memory_order_relaxed)) {
    size_t total = 0, available = 0;
    cuda_device_->get_device_memory_info(total, available);
    available = std::min(available, cuda_device_->dfv_preview_free);
    // Leave room for both the currently displayed geometry and the incoming
    // subdivision, its build workspace and the driver's residency margin.
    const size_t reserve = std::min(total / 6, size_t(3) << 30);
    const size_t estimate = size_t(num_states) * state_size;
    int divisor = 1;
    if (total && available < reserve + estimate) {
      divisor = available < reserve + estimate / 2 ? 4 : 2;
      if (available < reserve * 3 / 4) {
        divisor = 8;
      }
    }
    cuda_device_->dfv_preview_divisor = divisor;
    num_states /= divisor;
  }
  if (factor_str) {""")
    replace(cuda, '#  include "device/cuda/device_impl.h"',
            '#  include "device/cuda/device_impl.h"\n#  include <chrono>\n#  include <thread>')
    replace(cuda, "  cuda_assert(cuMemcpyHtoD((CUdeviceptr)device_pointer, host_pointer, size));",
            """  constexpr size_t step = 2u << 20;
  if (size <= step || !dfv_preview_active.load(std::memory_order_relaxed)) {
    cuda_assert(cuMemcpyHtoD((CUdeviceptr)device_pointer, host_pointer, size));
    return;
  }
  for (size_t offset = 0; offset < size; offset += step) {
    if (dfv_preview_submitting.load(std::memory_order_relaxed)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    cuda_assert(cuMemcpyHtoD((CUdeviceptr)device_pointer + offset,
                             static_cast<const char *>(host_pointer) + offset,
                             std::min(step, size - offset)));
    if (have_error()) break;
  }""")
    # 无设备分配、已迁移至共享内存、非 OptiX 或小表均使用原始路径。
    replace(cuda, """void CUDADevice::global_copy_to(device_memory &mem)
{
  if (!mem.device_pointer) {""",
            """void CUDADevice::global_copy_to(device_memory &mem)
{
  const size_t skip = mem.dfv_attribute_table ? mem.dfv_unchanged : 0;
  if (skip && mem.device_pointer && mem.is_resident(this) &&
      !(mem.is_shared(this) && mem.host_pointer == mem.shared_pointer)) {
    if (skip < mem.memory_size()) {
      copy_host_to_device((char *)mem.device_pointer + skip,
                          (char *)mem.host_pointer + skip, mem.memory_size() - skip);
    }
  }
  else if (!mem.device_pointer) {""")
    replace(cuda, """  const_copy_to(mem.global_name(), &mem.device_pointer, sizeof(mem.device_pointer));
}

void CUDADevice::global_free""",
            """  const_copy_to(mem.global_name(), &mem.device_pointer, sizeof(mem.device_pointer));
  mem.dfv_unchanged = mem.dfv_attribute_table && !have_error() ? mem.memory_size() : 0;
}

void CUDADevice::global_free""")
