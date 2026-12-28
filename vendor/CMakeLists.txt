# ufbx turns some decimal numbers into whole numbers without a check that they fit, which is undefined behavior, and has
# one buffer that can be too small. Its folder stays as its authors made it, so the build makes a corrected copy, which
# ufbx.c includes.
file(READ "${CMAKE_CURRENT_LIST_DIR}/ufbx/ufbx.c" impaws_UFBX)
string(REPLACE "\r\n" "\n" impaws_UFBX "${impaws_UFBX}") # git on Windows

function(impaws_correct from to)
    string(FIND "${impaws_UFBX}" "${from}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "vendor/ufbx/ufbx.c has changed: see whether vendor/CMakeLists.txt still has to correct\n${from}")
    endif()
    string(REPLACE "${from}" "${to}" text "${impaws_UFBX}")
    set(impaws_UFBX "${text}" PARENT_SCOPE)
endfunction()

# The bytes of a picture, and lists of yes and no: in binary files, in compressed lists, and in text files.
impaws_correct([[ufbxi_convert_parse_switch(uint8_t, (uint8_t), (uint8_t))]]
    [[ufbxi_convert_parse_switch(uint8_t, (uint8_t), (uint8_t)ufbxi_f64_to_i32)]])
impaws_correct([[(uint8_t)ufbxi_read_f32(val)]] [[(uint8_t)ufbxi_f64_to_i32(ufbxi_read_f32(val))]])
impaws_correct([[(uint8_t)ufbxi_read_f64(val)]] [[(uint8_t)ufbxi_f64_to_i32(ufbxi_read_f64(val))]])
set(impaws_NEXT_LINE [[ } break;
			case 'i': { int32_t *v = ufbxi_push(&uc->tmp_stack, int32_t, 1); ufbxi_check(v); *v = ufbxi_f64_to_i32(val);]])
impaws_correct("*v = (uint8_t)val;${impaws_NEXT_LINE}" "*v = (uint8_t)ufbxi_f64_to_i32(val);${impaws_NEXT_LINE}")
# The frame rate.
impaws_correct([[dst->value_int = (int64_t)value;]] [[dst->value_int = ufbxi_f64_to_i64(value);]])
# INT64_MAX as a double is one more than INT64_MAX.
impaws_correct([[ufbx_fabs(value) <= (double)INT64_MAX]] [[ufbx_fabs(value) < (double)INT64_MAX]])
# It has a place for each vertex, and is also used for the bones of a skin, of which there can be more.
impaws_correct([[sc->tmp_vertex_weights = ufbxi_push_zero(&sc->tmp, ufbx_real, mesh->num_vertices);]]
    [[sc->tmp_vertex_weights = ufbxi_push_zero(&sc->tmp, ufbx_real, ufbxi_max_sz(mesh->num_vertices, max_weights));]])

file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/corrected/ufbx_corrected.c" CONTENT "@impaws_UFBX@" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/ufbx/ufbx.c")
set(impaws_CORRECTED "${CMAKE_CURRENT_BINARY_DIR}/corrected" CACHE INTERNAL "")
