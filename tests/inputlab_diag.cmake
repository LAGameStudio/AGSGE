# Input Lab regression test: scripted input must produce exact diagnostic
# counts, a saved report, and a replay that matches the live run.
file(MAKE_DIRECTORY ${OUT})
set(data ${OUT}/inputlab-data)
file(REMOVE ${data}/inputlab-report.txt)

set(script
  --input 10:a                       # A once
  --input 20:thumbl                  # pending-verification aux input
  --input 25:ballleft+a              # trackball click: host also reports A; must credit Ball L only
  --input 30-60:left                 # 31-frame hold
  --input 40:ball=-60,0 --input 45:ball=60,-50 --input 50:ball=0,90   # all four directions
  --input 70:paddle=6000 --input 80:paddle=-6000                      # spinner both ways
  --input 100:b --input 103:b        # 2-frame tap, 1-frame gap, tap again: chatter
  --input 120:volup --input 122:x    # press right after a volume key: near-volume
  --input 140-800:y                  # held 11 s: stuck
  --input 820-865:select+start --input 880-925:select+start
  --input 940-985:select+start --input 1000-1045:select+start)      # four page turns: report

execute_process(COMMAND ${SIM} --headless 1100 --data ${data} ${script} --record ${OUT}/inputlab.gsgrec
                --screenshot ${OUT}/inputlab-live.bmp ${CART}
                OUTPUT_VARIABLE log RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "gsgsim failed (${r}):\n${log}")
endif()

function(expect_watch name op value)
  if(NOT log MATCHES "watch ${name} = ([-0-9]+)")
    message(FATAL_ERROR "watch ${name} missing:\n${log}")
  endif()
  if(NOT (${CMAKE_MATCH_1} ${op} ${value}))
    message(FATAL_ERROR "watch ${name} = ${CMAKE_MATCH_1}, expected ${op} ${value}\n${log}")
  endif()
endfunction()

expect_watch(presses_a EQUAL 1)
expect_watch(presses_ball_left EQUAL 1)
expect_watch(presses_thumbl EQUAL 1)
expect_watch(ball_dirs EQUAL 15)
expect_watch(spin_cw GREATER 7)
expect_watch(spin_ccw GREATER 7)
expect_watch(chatter_total EQUAL 1)
expect_watch(phantom_total EQUAL 1)
expect_watch(stuck_total EQUAL 1)
expect_watch(boot_total EQUAL 0)
expect_watch(raw_mode EQUAL 2)
expect_watch(page EQUAL 4)
expect_watch(report_saved EQUAL 1)
expect_watch(total_confirmed EQUAL 31)
expect_watch(total_pending EQUAL 6)

file(READ ${data}/inputlab-report.txt report)
foreach(line "VERDICT: FAULTS FOUND" "B        chatter x1" "Y        held >10s" "X        near-volume press x1"
             "Thumb L ? BTN_THUMBL" "Trackball: L60 R60 U50 D90")
  string(FIND "${report}" "${line}" at)
  if(at LESS 0)
    message(FATAL_ERROR "report lacks '${line}':\n${report}")
  endif()
endforeach()

execute_process(COMMAND ${SIM} --headless 1100 --data ${OUT}/inputlab-replay --replay ${OUT}/inputlab.gsgrec
                --screenshot ${OUT}/inputlab-replay.bmp ${CART} RESULT_VARIABLE r2)
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/inputlab-live.bmp ${OUT}/inputlab-replay.bmp
                RESULT_VARIABLE same)
if(NOT r2 EQUAL 0 OR NOT same EQUAL 0)
  message(FATAL_ERROR "Input Lab replay diverged from live run (replay=${r2})")
endif()
message(STATUS "Input Lab counts, report and replay all match")
