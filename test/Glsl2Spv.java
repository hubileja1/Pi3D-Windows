// Compiles mc_shaders.glsl to a C header with LWJGL's shaderc.
// java --enable-native-access=ALL-UNNAMED -cp <lwjgl, lwjgl-shaderc and their arm64 native jars> Glsl2Spv.java IN OUT
// SPDX-License-Identifier: MIT
import static org.lwjgl.util.shaderc.Shaderc.*;
import java.nio.*;
import java.nio.file.*;

public class Glsl2Spv {
    public static void main(String[] a) throws Exception {
        String[] parts = Files.readString(Path.of(a[0])).replace("\r\n", "\n").split("(?m)^//// ");
        String head = parts[0].substring(parts[0].indexOf("#version"));
        StringBuilder out = new StringBuilder("/* Generated from mc_shaders.glsl by Glsl2Spv.java */\n");
        long c = shaderc_compiler_initialize(), o = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(o, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_2);
        shaderc_compile_options_set_optimization_level(o, shaderc_optimization_level_performance);
        for (int i = 1; i < parts.length; i++) {
            int nl = parts[i].indexOf('\n');
            String[] n = parts[i].substring(0, nl).trim().split(" ");
            boolean vert = n[1].equals("vert"), comp = n[1].equals("comp");
            long r = shaderc_compile_into_spv(c, head + parts[i].substring(nl), vert ? shaderc_vertex_shader : comp ? shaderc_compute_shader : shaderc_fragment_shader,
                                              n[0] + "." + n[1], "main", o);
            if (shaderc_result_get_compilation_status(r) != shaderc_compilation_status_success)
                throw new Exception(shaderc_result_get_error_message(r));
            IntBuffer w = shaderc_result_get_bytes(r).order(ByteOrder.LITTLE_ENDIAN).asIntBuffer();
            out.append("static const uint32_t ").append(vert ? "vs_" : comp ? "cs_" : "fs_").append(n[0]).append("[] = {");
            while (w.hasRemaining()) out.append("0x").append(Integer.toHexString(w.get())).append(',');
            out.append("};\n");
        }
        Files.writeString(Path.of(a[1]), out);
        System.out.println((parts.length - 1) + " shaders");
    }
}
