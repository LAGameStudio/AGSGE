# Go Speed throttle replays gsgrun's loop on a device clock: a fast device keeps
# 60 Hz simulation and screen, a full-frame 34 ms upload caps Lumen's screen rate,
# a device far too slow drops ticks, a bad profile file is named and falls back to
# built-in estimates, and none of it changes game state.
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
expect("on a Go: simulation [0-9.]+ Hz \\([0-9]+ ticks dropped\\), screen [0-9.]+ fps" "device rates")
expect("upload 34\\.00 ms per shown frame" "full 1024x600 upload costs the measured 34 ms")
string(REGEX MATCH "screen ([0-9]+)\\.[0-9] fps" _ "${log}")
if(CMAKE_MATCH_1 GREATER 20)
  message(FATAL_ERROR "34 ms full-frame upload must keep Lumen's screen at 20 fps or less:\n${log}")
endif()
watches_of("${log}" state_go)
if(NOT state_go STREQUAL state_off)
  message(FATAL_ERROR "throttle changed game state:\n${state_off}\nvs\n${state_go}")
endif()

file(WRITE ${OUT}/slow-perf.txt "[slow]\nlabel Slow test device\nsource measured\nbench_version 1\nbench_us 100000000\npresent_us 0\nrefresh_hz 60\nvsync 1\n")
run_sim(slow --perf ${OUT}/slow-perf.txt)
expect("Go speed \\[slow\\] Slow test device \\(measured\\)" "a measured profile becomes the default")
expect("simulation 0\\.[0-9] Hz \\([1-9][0-9]* ticks dropped\\)" "a device far too slow drops ticks")

file(WRITE ${OUT}/fast-perf.txt "[fast]\nsource measured\nbench_version 1\nbench_us 1\nupload_us 0\nrefresh_hz 60\nvsync 1\n")
run_sim(fast --perf ${OUT}/fast-perf.txt)
expect("on a Go: simulation 60\\.0 Hz \\(0 ticks dropped\\), screen 60\\.0 fps" "a fast device keeps 60 Hz")

file(WRITE ${OUT}/old-perf.txt "[old]\nbench_version 0\nbench_us 9000\nspeed 3\n")
run_sim(old --perf ${OUT}/old-perf.txt)
expect("warning line 4: unknown key 'speed'" "unknown keys are named")
expect("warning \\[old\\] skipped: bench_version is not 1" "stale bench results are refused")
expect("Go speed \\[go\\] GameStation Go \\(estimate\\) from" "falls back to built-in estimates")
