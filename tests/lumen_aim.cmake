# Lumen aim regression test: D-pad alone must reach every side of the screen,
# and D-pad left/right must not turn the shield (that belongs to paddle, L1/R1).
# Screen is 1024x600 with the core at (512,300); the reticle starts at (672,300).
file(MAKE_DIRECTORY ${OUT})

function(lumen_watches spec_var out_prefix)
  execute_process(COMMAND ${SIM} --headless 200 --data ${OUT}/aim-data --input 60:start ${${spec_var}} ${CART}
                  OUTPUT_VARIABLE log RESULT_VARIABLE r)
  if(NOT r EQUAL 0)
    message(FATAL_ERROR "gsgsim failed (${r}):\n${log}")
  endif()
  foreach(name mode aim_x aim_y shield_angle)
    if(NOT log MATCHES "watch ${name} = ([-0-9.]+)")
      message(FATAL_ERROR "watch ${name} missing from output:\n${log}")
    endif()
    set(${out_prefix}_${name} ${CMAKE_MATCH_1} PARENT_SCOPE)
  endforeach()
endfunction()

function(expect what)
  if(NOT (${ARGN}))
    message(FATAL_ERROR "${what}")
  endif()
endfunction()

# Up-left: reticle must cross to the left half (the reported bug) and the top.
set(ul --input 70-150:left+up)
lumen_watches(ul UL)
expect("game did not start (mode=${UL_mode})" ${UL_mode} EQUAL 1)
expect("D-pad left left reticle at x=${UL_aim_x}, expected left side" ${UL_aim_x} LESS 200)
expect("D-pad up left reticle at y=${UL_aim_y}, expected top" ${UL_aim_y} LESS 100)
expect("D-pad left turned shield to ${UL_shield_angle}" ${UL_shield_angle} EQUAL 0)

# Down-right: opposite corner.
set(dr --input 70-150:right+down)
lumen_watches(dr DR)
expect("D-pad right left reticle at x=${DR_aim_x}" ${DR_aim_x} GREATER 900)
expect("D-pad down left reticle at y=${DR_aim_y}" ${DR_aim_y} GREATER 500)

# Shoulders still turn the shield; trackball still aims left.
set(sh --input 70-90:l1 --input 100:ball=-300,0)
lumen_watches(sh SH)
expect("L1 did not turn shield (${SH_shield_angle})" NOT ${SH_shield_angle} EQUAL 0)
expect("trackball did not move reticle left (x=${SH_aim_x})" ${SH_aim_x} LESS 400)

message(STATUS "Lumen aim reaches all sides with D-pad and trackball; shield follows L1/R1")
