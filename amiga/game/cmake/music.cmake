# Music conversion needs ffmpeg; without it the game simply runs silent.
if(FFMPEG)
  execute_process(COMMAND "${PY}" "${SCRIPT}" --data "${DATA}" --out "${OUT}" RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(WARNING "make_music.py failed; no music")
  endif()
else()
  message(STATUS "ffmpeg not found: no music files")
endif()
