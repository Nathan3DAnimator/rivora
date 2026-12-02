# (2026-11-27) spawn_hitch_game's package from a Content of its own: the editor copied into an emptied folder and run
# there, as in a new build folder. Package Game takes the whole Content beside the editor, so BP_DIR's package grew with
# whatever the tests run before had left there (5 imported meshes in a new folder, 83 in a used one) and the measure with it.
# -DBIN=<the editors' folder> -DEDITOR=<its editor> -DWORK=<emptied> -DOUT=<the package's folder>
file(REMOVE_RECURSE "${WORK}" "${OUT}")
file(MAKE_DIRECTORY "${WORK}")
file(GLOB files "${BIN}/*.dll")
get_filename_component(name "${EDITOR}" NAME)
file(COPY "${EDITOR}" ${files} DESTINATION "${WORK}")
foreach(game rivora_game.exe realengine_game.exe) # (the packaged game's executable, beside the editor)
    if(EXISTS "${BIN}/${game}")
        file(COPY "${BIN}/${game}" DESTINATION "${WORK}")
    endif()
endforeach()
execute_process(COMMAND "${WORK}/${name}" --validation --bp-test --bp-package "${OUT}" --bench 2
                WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE code OUTPUT_VARIABLE log ERROR_VARIABLE log)
message("${log}")
if(NOT code EQUAL 0)
    message(FATAL_ERROR "FAIL: hitch_package: the editor ended with ${code}")
endif()
