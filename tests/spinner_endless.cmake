# The Go's spinner is endless: 200 detents one way, then 200 back, must all
# register. The old absolute paddle saturated after 64 detents and went silent.
# Runs once per simulated key mode: 12 reports the spinner as a wrapping ABS_Z
# position and keeps the keypad; 25 reports REL_X detents and silences the keypad.
if(NOT DEFINED MODE)
  set(MODE 12)
endif()
file(MAKE_DIRECTORY ${OUT})
execute_process(COMMAND ${SIM} --headless 440 --key-mode ${MODE} --data ${OUT}/spinner-data-${MODE}
                --input 5:key=5 --input 10-209:spin=1 --input 220-419:spin=-1 ${CART}
                OUTPUT_VARIABLE log RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "gsgsim failed (${r}):\n${log}")
endif()
if(MODE EQUAL 25)
  set(key5 0)
else()
  set(key5 1)
endif()
foreach(pair "spin_cw;200" "spin_ccw;200" "presses_key5;${key5}")
  list(GET pair 0 name)
  list(GET pair 1 want)
  if(NOT log MATCHES "watch ${name} = ([-0-9]+)")
    message(FATAL_ERROR "watch ${name} missing:\n${log}")
  endif()
  if(NOT CMAKE_MATCH_1 EQUAL want)
    message(FATAL_ERROR "key mode ${MODE}: watch ${name} = ${CMAKE_MATCH_1}, expected ${want}\n${log}")
  endif()
endforeach()
