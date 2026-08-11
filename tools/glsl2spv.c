/*
**  glsl2spv — minimal GLSL -> SPIR-V compiler for tools/compile_shaders.sh.
**  Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
**  Copyright 2026 Retro42
**
**  This program is free software: you can redistribute it and/or modify
**  it under the terms of the GNU General Public License as published by
**  the Free Software Foundation, either version 3 of the License, or
**  (at your option) any later version.
**
**  This program is distributed in the hope that it will be useful,
**  but WITHOUT ANY WARRANTY; without even the implied warranty of
**  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**  GNU General Public License for more details.
**
**  You should have received a copy of the GNU General Public License
**  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** Fallback for machines without glslangValidator (Fedora ships no glslang binary by default;
** `sudo dnf install glslang spirv-tools` when convenient). Links the system libshaderc, which
** wraps the same Khronos glslang, targeting the same Vulkan 1.1 environment. Optimization is OFF
** (mirrors plain glslangValidator output and the plan's §7 "no spirv-opt in the shipping path").
**
** Build (done by compile_shaders.sh):
**   cc -O1 -o glsl2spv glsl2spv.c -Iinclude \
**      $(ls /usr/lib64/libshaderc_shared.so /usr/lib64/libshaderc_shared.so.1 2>/dev/null | head -1)
**
** Usage: glsl2spv <in.{vert|frag|comp}> <out.spv> [-Dmacro=value ...]
*/
#include <shaderc/shaderc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: glsl2spv <in.{vert|frag|comp}> <out.spv> [-Dmacro=value ...]\n"); return 2; }
    const char* in = argv[1];
    const char* out = argv[2];

    shaderc_shader_kind kind;
    const char* dot = strrchr(in, '.');
    if      (dot && !strcmp(dot, ".vert")) kind = shaderc_vertex_shader;
    else if (dot && !strcmp(dot, ".frag")) kind = shaderc_fragment_shader;
    else if (dot && !strcmp(dot, ".comp")) kind = shaderc_compute_shader;
    else { fprintf(stderr, "glsl2spv: unknown stage extension: %s\n", in); return 2; }

    FILE* f = fopen(in, "rb");
    if (!f) { fprintf(stderr, "glsl2spv: cannot open %s\n", in); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char* src = (char*)malloc((size_t)n);
    if (fread(src, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "glsl2spv: short read on %s\n", in); return 1; }
    fclose(f);

    shaderc_compiler_t comp = shaderc_compiler_initialize();
    shaderc_compile_options_t opt = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(opt, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_1);
    shaderc_compile_options_set_optimization_level(opt, shaderc_optimization_level_zero);
    for (int i = 3; i < argc; ++i) {
        if (strncmp(argv[i], "-D", 2) != 0) { fprintf(stderr, "glsl2spv: unknown option %s\n", argv[i]); return 2; }
        const char* name = argv[i] + 2;
        const char* eq = strchr(name, '=');
        if (eq) shaderc_compile_options_add_macro_definition(opt, name, (size_t)(eq - name), eq + 1, strlen(eq + 1));
        else    shaderc_compile_options_add_macro_definition(opt, name, strlen(name), NULL, 0);
    }
    shaderc_compilation_result_t res = shaderc_compile_into_spv(comp, src, (size_t)n, kind, in, "main", opt);
    if (shaderc_result_get_compilation_status(res) != shaderc_compilation_status_success) {
        fprintf(stderr, "glsl2spv: %s\n", shaderc_result_get_error_message(res));
        return 1;
    }
    FILE* o = fopen(out, "wb");
    if (!o) { fprintf(stderr, "glsl2spv: cannot write %s\n", out); return 1; }
    fwrite(shaderc_result_get_bytes(res), 1, shaderc_result_get_length(res), o);
    fclose(o);
    return 0;
}
