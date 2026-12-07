function(rage9re_add_shader_header shader stage entry output symbol)
  set(output_file "${RAGE9RE_GENERATED_DIR}/shaders/${output}.h")
  add_custom_command(
    OUTPUT "${output_file}"
    COMMAND
      "${RAGE9RE_DXC_EXECUTABLE}"
      -nologo
      -spirv
      -fspv-target-env=vulkan1.1
      -fspv-entrypoint-name=main
      -T "${stage}"
      -E "${entry}"
      -Fh "${output_file}"
      -Vn "${symbol}"
      "${PROJECT_SOURCE_DIR}/assets/shaders/${shader}"
    DEPENDS
      "${PROJECT_SOURCE_DIR}/assets/shaders/${shader}"
      "${RAGE9RE_DXC_EXECUTABLE}"
    COMMENT "Compiling ${shader}:${entry} to SPIR-V"
    VERBATIM
  )
  set_property(GLOBAL APPEND PROPERTY RAGE9RE_SHADER_OUTPUTS "${output_file}")
endfunction()

rage9re_add_shader_header(vector.hlsl vs_6_0 vectorVertex vector_vertex kVectorVertexSpv)
rage9re_add_shader_header(vector.hlsl ps_6_0 vectorPixel vector_pixel kVectorPixelSpv)
rage9re_add_shader_header(
  vector.hlsl vs_6_0 compositeVertex composite_vertex kCompositeVertexSpv
)
rage9re_add_shader_header(
  vector.hlsl ps_6_0 compositePixel composite_pixel kCompositePixelSpv
)

rage9re_add_shader_header(text.hlsl vs_6_0 textVertex text_vertex kTextVertexSpv)
rage9re_add_shader_header(text.hlsl ps_6_0 textPixel text_pixel kTextPixelSpv)

rage9re_add_shader_header(model.hlsl vs_6_0 modelVertex model_vertex kModelVertexSpv)
rage9re_add_shader_header(model.hlsl ps_6_0 modelPixel model_pixel kModelPixelSpv)

rage9re_add_shader_header(world.hlsl vs_6_0 skyVertex sky_vertex kSkyVertexSpv)
rage9re_add_shader_header(world.hlsl ps_6_0 skyPixel sky_pixel kSkyPixelSpv)
rage9re_add_shader_header(
  world.hlsl vs_6_0 surfaceVertex surface_vertex kSurfaceVertexSpv
)
rage9re_add_shader_header(
  world.hlsl ps_6_0 surfacePixel surface_pixel kSurfacePixelSpv
)

rage9re_add_shader_header(
  post.hlsl vs_6_0 fullscreenVertex fullscreen_vertex kFullscreenVertexSpv
)
rage9re_add_shader_header(post.hlsl ps_6_0 copyPixel copy_pixel kCopyPixelSpv)
rage9re_add_shader_header(post.hlsl ps_6_0 blurPixel blur_pixel kBlurPixelSpv)
rage9re_add_shader_header(
  post.hlsl vs_6_0 regionVertex region_vertex kRegionVertexSpv
)
rage9re_add_shader_header(post.hlsl ps_6_0 regionPixel region_pixel kRegionPixelSpv)

get_property(shader_outputs GLOBAL PROPERTY RAGE9RE_SHADER_OUTPUTS)
add_custom_target(rage9re_shaders DEPENDS ${shader_outputs})

