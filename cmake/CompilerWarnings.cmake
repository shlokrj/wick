function(wick_set_project_warnings target)
  get_target_property(target_type "${target}" TYPE)
  if(target_type STREQUAL "INTERFACE_LIBRARY")
    set(warning_scope INTERFACE)
  else()
    set(warning_scope PRIVATE)
  endif()

  if(MSVC)
    target_compile_options("${target}" "${warning_scope}" /W4 /permissive-)
    if(WICK_WARNINGS_AS_ERRORS)
      target_compile_options("${target}" "${warning_scope}" /WX)
    endif()
  else()
    target_compile_options(
      "${target}"
      "${warning_scope}"
      -Wall
      -Wextra
      -Wpedantic
      -Wconversion
      -Wsign-conversion
      -Wshadow
      -Wold-style-cast
      -Wcast-align
      -Woverloaded-virtual
      -Wnull-dereference
      -Wdouble-promotion
      -Wformat=2
    )
    if(WICK_WARNINGS_AS_ERRORS)
      target_compile_options("${target}" "${warning_scope}" -Werror)
    endif()
  endif()
endfunction()
