# Included only by the release CI, after project() and before dependencies.
# Defer until the Ruby target has been created.
function(_urge_ci_static_link)
  # Ruby's platform probes use bare -lz, outside FindZLIB's imported target.
  get_target_property(_ruby_libs ruby-static INTERFACE_LINK_LIBRARIES)
  list(TRANSFORM _ruby_libs REPLACE "^z$" "${URGE_CI_STATIC_DEPS_PREFIX}/lib/libz.a")
  string(REPLACE "$<LINK_ONLY:z>"
    "$<LINK_ONLY:${URGE_CI_STATIC_DEPS_PREFIX}/lib/libz.a>" _ruby_libs "${_ruby_libs}")
  set_property(TARGET ruby-static PROPERTY INTERFACE_LINK_LIBRARIES "${_ruby_libs}")
endfunction()

cmake_language(DEFER CALL _urge_ci_static_link)
