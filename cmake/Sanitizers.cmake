function(rune_enable_sanitizers target)
  if(NOT RUNE_ENABLE_SANITIZERS)
    return()
  endif()

  if(MSVC)
    message(FATAL_ERROR "RUNE_ENABLE_SANITIZERS is not supported with MSVC")
  endif()

  get_target_property(target_type "${target}" TYPE)
  if(target_type STREQUAL "INTERFACE_LIBRARY")
    set(sanitizer_scope INTERFACE)
  else()
    set(sanitizer_scope PRIVATE)
  endif()

  target_compile_options(
    "${target}"
    "${sanitizer_scope}"
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
  )
  target_link_options(
    "${target}"
    "${sanitizer_scope}"
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
  )
endfunction()
