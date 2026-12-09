# The Go's spinner is endless: 200 detents one way, then 200 back, must all
# register. The old absolute paddle saturated after 64 detents and went silent.
file(MAKE_DIRECTORY ${OUT})
execute_process(COMMAND ${SIM} --headless 440 --data ${OUT}/spinner-data
                --input 10-209:spin=1 --input 220-419:spin=-1 ${CART}
                OUTPUT_VARIABLE log RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "gsgsim failed (${r}):\n${log}")
endif()
foreach(pair "spin_cw;200" "spin_ccw;200")
  list(GET pair 0 name)
  list(GET pair 1 want)
  if(NOT log MATCHES "watch ${name} = ([-0-9]+)")
    message(FATAL_ERROR "watch ${name} missing:\n${log}")
  endif()
  if(NOT CMAKE_MATCH_1 EQUAL want)
    message(FATAL_ERROR "watch ${name} = ${CMAKE_MATCH_1}, expected ${want}: spinner stopped registering\n${log}")
  endif()
endforeach()
