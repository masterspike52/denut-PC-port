# Files as a part of a program, on the systems that have no resources for it; src/platform/embedded.h finds them again.

# denut_embed(<target> <number> <file> [<number> <file> ...])
function(denut_embed target)
    set(folder ${CMAKE_BINARY_DIR}/embedded)
    set(assembly "")
    set(names "")
    set(entries "")
    set(files "")
    if(APPLE)
        set(section ".section __TEXT,__const")
        set(prefix "_")
    else()
        set(section ".section .rodata,\"a\"")
        set(prefix "")
    endif()
    set(left ${ARGN})
    while(left)
        list(POP_FRONT left number file)
        set(name "denut_embedded_${number}")
        string(APPEND assembly ".globl ${prefix}${name}\n.globl ${prefix}${name}_end\n.balign 16\n"
            "${prefix}${name}:\n.incbin \"${file}\"\n${prefix}${name}_end:\n")
        string(APPEND names "extern const uint8_t ${name}[];\nextern const uint8_t ${name}_end[];\n")
        string(APPEND entries "    {${number}, ${name}, ${name}_end},\n")
        list(APPEND files ${file})
    endwhile()
    if(NOT APPLE)
        string(APPEND assembly ".section .note.GNU-stack,\"\",%progbits\n")
    endif()
    file(CONFIGURE OUTPUT ${folder}/${target}.S @ONLY CONTENT "@section@\n@assembly@")
    file(CONFIGURE OUTPUT ${folder}/${target}.cpp @ONLY CONTENT [[
#include "platform/embedded.h"

extern "C"
{
@names@}

namespace platform
{
std::span<const EmbeddedEntry> EmbeddedEntries()
{
    static const EmbeddedEntry entries[] = {
@entries@    };
    return entries;
}
} // namespace platform
]])
    set_source_files_properties(${folder}/${target}.S PROPERTIES OBJECT_DEPENDS "${files}")
    target_sources(${target} PRIVATE ${folder}/${target}.S ${folder}/${target}.cpp)
endfunction()
