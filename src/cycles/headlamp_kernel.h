#pragma once

CCL_NAMESPACE_BEGIN

// 灯与针孔相机同位，沿原相机光线返回即可。透明裁切仍由相机路径处理。
// 单独求值使头灯不占 HDRI 的采样份额，也无需影子路径或更新光源树。
ccl_device_inline void dfv_headlamp_surface(KernelGlobals kg,
                                            IntegratorState state,
                                            ccl_private ShaderData *sd,
                                            ccl_global float *ccl_restrict render_buffer)
{
  if (!(INTEGRATOR_STATE(state, path, visibility) & PATH_RAY_VISIBILITY_CAMERA) ||
      kernel_data.cam.dfv_headlamp_gain == 0.0f ||
      !(sd->flag & (SD_BSDF_HAS_EVAL | SD_BSSRDF)) ||
      (kernel_data.integrator.filter_closures & FILTER_CLOSURE_DIRECT_LIGHT)) {
    return;
  }

  const Transform camera = kernel_data.cam.cameratoworld;
  const float3 forward = make_float3(camera.x.z, camera.y.z, camera.z.z);
  const float cosine = -dot(sd->wi, forward);
  const float cone = smoothstepf((cosine - kernel_data.cam.dfv_headlamp_outer) *
                                 kernel_data.cam.dfv_headlamp_inv_width);
  if (cone == 0.0f) {
    return;
  }

  Spectrum response = zero_spectrum();
  for (int i = 0; i < sd->num_closure; ++i) {
    const ccl_private ShaderClosure *sc = &sd->closure[i];
    if (CLOSURE_IS_BSDF(sc->type) && !CLOSURE_IS_BSDF_SINGULAR(sc->type)) {
      float pdf;
      response += sc->weight * bsdf_eval(kg, sd, sc, sd->wi, &pdf);
    }
    else if (CLOSURE_IS_BSSRDF(sc->type)) {
      // 头灯只提供直接光，皮肤的次表面分量按入射处的局部漫反射近似。
      response += sc->weight * (M_1_PI_F * fmaxf(0.0f, dot(sc->N, sd->wi)));
    }
  }

  // 4 米处照度减半，近摄时保持有限。相机方向的雾衰减已计入材质权重。
  const float gain = M_PI_F * kernel_data.cam.dfv_headlamp_gain * cone /
                     (1.0f + sqr(sd->ray_length * 0.25f));
  Spectrum contribution = INTEGRATOR_STATE(state, path, throughput) * response * gain *
                          dfv_fog_segment(kg, sd->P, sd->wi, sd->ray_length, false, false);
  film_clamp_light(kg, &contribution, 0);
  film_write_combined_pass(kg,
                           INTEGRATOR_STATE(state, path, visibility),
                           INTEGRATOR_STATE(state, path, flag),
                           INTEGRATOR_STATE(state, path, sample),
                           contribution,
                           film_pass_pixel_render_buffer(kg, state, render_buffer));
}

CCL_NAMESPACE_END
