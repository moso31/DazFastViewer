file(READ "${PTX}" code)
file(WRITE "${PTX}.h" "static const char preview_ptx[]=\n")
# MSVC 限制单个字符串字面量长度。
string(LENGTH "${code}" length)
foreach(offset RANGE 0 ${length} 12000)
  string(SUBSTRING "${code}" ${offset} 12000 piece)
  file(APPEND "${PTX}.h" "R\"ptx(${piece})ptx\"\n")
endforeach()
file(APPEND "${PTX}.h" ";\n")
