# Go Speed throttle: estimates must be reported against the device frame budget,
# a profile too slow for Lumen must flag every frame, a bad profile file must be
# named and fall back to built-in estimates, and none of it may change game state.
file(MAKE_DIRECTORY ${OUT})

function(run_sim name)
  execute_process(COMMAND ${SIM} --headless 120 --data ${OUT}/speed-data --input 30:start --input 31-119:right+a
                  ${ARGN} ${CART}
                  OUTPUT_VARIABLE out RESULT_VARIABLE r)
  if(NOT r EQUAL 0)
    message(FATAL_ERROR "gsgsim ${name} failed (${r}):\n${out}")
  endif()
  set(log "${out}" PARENT_SCOPE)
endfunction()

function(expect pattern why)
  if(NOT log MATCHES "${pattern}")
    message(FATAL_ERROR "${why}\nexpected /${pattern}/ in:\n${log}")
  endif()
endfunction()

function(watches_of text var)
  string(REGEX MATCHALL "watch [a-z_]+ = [^\n]*" w "${text}")
  set(${var} "${w}" PARENT_SCOPE)
endfunction()

run_sim(off --throttle off)
if(log MATCHES "Go speed")
  message(FATAL_ERROR "--throttle off must not report Go speed:\n${log}")
endif()
watches_of("${log}" state_off)

run_sim(go --throttle go --perf ${SRC}/tools/gsg-perf.txt)
expect("Go speed \\[go\\] GameStation Go \\(estimate\\)" "default profile from tools/gsg-perf.txt")
expect("budget 16\\.67 ms; [0-9]+ of 120 frames over budget" "60 Hz budget and frame count")
watches_of("${log}" state_go)
if(NOT state_go STREQUAL state_off)
  message(FATAL_ERROR "throttle changed game state:\n${state_off}\nvs\n${state_go}")
endif()

file(WRITE ${OUT}/slow-perf.txt "[slow]\nlabel Slow test device\nsource measured\nbench_version 1\nbench_us 100000000\npresent_us 0\nrefresh_hz 60\nvsync 1\n")
run_sim(slow --perf ${OUT}/slow-perf.txt)
expect("Go speed \\[slow\\] Slow test device \\(measured\\)" "a measured profile becomes the default")
expect("120 of 120 frames over budget" "a device 100000x too slow misses every frame")

file(WRITE ${OUT}/old-perf.txt "[old]\nbench_version 0\nbench_us 9000\nspeed 3\n")
run_sim(old --perf ${OUT}/old-perf.txt)
expect("warning line 4: unknown key 'speed'" "unknown keys are named")
expect("warning \\[old\\] skipped: bench_version is not 1" "stale bench results are refused")
expect("Go speed \\[go\\] GameStation Go \\(estimate\\) from" "falls back to built-in estimates")
