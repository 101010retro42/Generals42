/*
**  spv_crosscheck — driver cross-checks that de-risked the build-time SPIR-V precompile port.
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

//  CHECK 1  zero-stride vertex bindings: stride=0, inputRate=VERTEX, attribute read by the shader.
//           Draw + readback on every physical device, validation layer on. Every vertex must read
//           the same value and the layer must stay silent.
//  CHECK 2  spec-constant folding: a fragment module shaped like the future ff.frag (8 unrolled
//           stages, switch on spec constants around texture(uTexN)) specialized down to 1 live
//           texture arg. VK_KHR_pipeline_executable_properties disassembly is dumped; count
//           image_sample (RADV) occurrences.
//  CHECK 3  pipeline-creation cost of the big module vs a small specialized module (today's shape),
//           over several spec-constant sets.
//
// Build: g++ -O1 -o spv_crosscheck spv_crosscheck.cpp -lvulkan /usr/lib64/libshaderc_shared.so.1
//        (shaderc header vendored under tools/include)
#include <vulkan/vulkan.h>
#include <shaderc/shaderc.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_valErrors = 0, g_valWarnings = 0;
static VKAPI_ATTR VkBool32 VKAPI_CALL DebugCB(VkDebugUtilsMessageSeverityFlagBitsEXT sev,
    VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)   { ++g_valErrors;   printf("  [VAL-ERR] %s\n", data->pMessage); }
    if (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) { ++g_valWarnings; printf("  [VAL-WRN] %s\n", data->pMessage); }
    return VK_FALSE;
}

static std::vector<uint32_t> Compile(const std::string& src, shaderc_shader_kind kind, const char* label) {
    static shaderc_compiler_t comp = shaderc_compiler_initialize();
    shaderc_compile_options_t opt = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(opt, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_1);
    shaderc_compile_options_set_optimization_level(opt, shaderc_optimization_level_performance);
    shaderc_compilation_result_t res = shaderc_compile_into_spv(comp, src.c_str(), src.size(), kind, label, "main", opt);
    std::vector<uint32_t> spv;
    if (shaderc_result_get_compilation_status(res) != shaderc_compilation_status_success)
        printf("  COMPILE FAIL (%s): %s\n", label, shaderc_result_get_error_message(res));
    else {
        size_t n = shaderc_result_get_length(res);
        const uint32_t* w = (const uint32_t*)shaderc_result_get_bytes(res);
        spv.assign(w, w + n / 4);
    }
    shaderc_result_release(res); shaderc_compile_options_release(opt);
    return spv;
}

// ---------------------------------------------------------------------------
// GLSL sources
// ---------------------------------------------------------------------------

// CHECK 1: color comes from location 2, which the pipeline feeds from a stride-0 binding.
static const char* kZsVert = R"(#version 450
layout(location=0) in vec4 aPos;
layout(location=2) in vec4 aColor;
layout(location=0) out vec4 vColor;
void main() { gl_Position = aPos; vColor = aColor; }
)";
static const char* kZsFrag = R"(#version 450
layout(location=0) in vec4 vColor;
layout(location=0) out vec4 FragColor;
void main() { FragColor = vColor; }
)";

// Passthrough VS matching the big FF fragment module's varyings.
static const char* kFFVert = R"(#version 450
layout(location=0) in vec4 aPos;
layout(location=0) out vec4 vDiffuse;
layout(location=1) out vec4 vSpecular;
layout(location=2) out vec4 vTexCoord0;
layout(location=3) out vec4 vTexCoord1;
layout(location=4) out vec4 vTexCoord2;
layout(location=5) out vec4 vTexCoord3;
layout(location=6) out float vFogFactor;
void main() {
    gl_Position = aPos;
    vDiffuse = vec4(1.0); vSpecular = vec4(0.0);
    vTexCoord0 = aPos; vTexCoord1 = aPos; vTexCoord2 = aPos; vTexCoord3 = aPos;
    vFogFactor = 1.0;
}
)";

// The future ff.frag, at full size: 8 unrolled stages, every combiner op and arg source behind
// spec constants, alpha test with spec-constant func+ref, fog, grayscale. Mirrors the §6.2 map.
static std::string BigFFFrag(int maxStages = 8) {
    std::string s = "#version 450\n";
    const int NST = maxStages;
    s += "layout(std140, set=0, binding=0) uniform Constants { vec4 uTextureFactor; vec4 uFogColor; } ubo;\n";
    for (int i = 0; i < 8; ++i)
        s += "layout(set=0, binding=" + std::to_string(i + 1) + ") uniform sampler2D uTex" + std::to_string(i) + ";\n";
    s += "layout(location=0) in vec4 vDiffuse;\n"
         "layout(location=1) in vec4 vSpecular;\n"
         "layout(location=2) in vec4 vTexCoord0;\n"
         "layout(location=3) in vec4 vTexCoord1;\n"
         "layout(location=4) in vec4 vTexCoord2;\n"
         "layout(location=5) in vec4 vTexCoord3;\n"
         "layout(location=6) in float vFogFactor;\n"
         "layout(location=0) out vec4 FragColor;\n";
    // spec constants: 0 stageCount, 5 fog, 6 alphaFunc, 7 alphaRef, 8 grayscale;
    // per-stage blocks at 16+ (colorOp) 24+ (cA1) 32+ (cA2) 40+ (alphaOp) 48+ (aA1) 56+ (aA2) 64+ (tcIdx)
    s += "layout(constant_id=0) const int SC_STAGES = 1;\n"
         "layout(constant_id=5) const int SC_FOG = 0;\n"
         "layout(constant_id=6) const int SC_AFUNC = 8;\n"
         "layout(constant_id=7) const float SC_AREF = 0.376471;\n"
         "layout(constant_id=8) const int SC_GRAY = 0;\n";
    for (int i = 0; i < 8; ++i) {
        std::string n = std::to_string(i);
        s += "layout(constant_id=" + std::to_string(16 + i) + ") const int SC_COP" + n + " = 0;\n";
        s += "layout(constant_id=" + std::to_string(24 + i) + ") const int SC_CA1" + n + " = 0;\n";
        s += "layout(constant_id=" + std::to_string(32 + i) + ") const int SC_CA2" + n + " = 0;\n";
        s += "layout(constant_id=" + std::to_string(40 + i) + ") const int SC_AOP" + n + " = 0;\n";
        s += "layout(constant_id=" + std::to_string(48 + i) + ") const int SC_AA1" + n + " = 0;\n";
        s += "layout(constant_id=" + std::to_string(56 + i) + ") const int SC_AA2" + n + " = 0;\n";
        s += "layout(constant_id=" + std::to_string(64 + i) + ") const int SC_TC" + n + " = 0;\n";
    }
    s += "vec2 tc(int idx) { switch (idx) { case 1: return vTexCoord1.xy; case 2: return vTexCoord2.xy;"
         " case 3: return vTexCoord3.xy; default: return vTexCoord0.xy; } }\n";
    s += "void main() {\n    vec4 current = vDiffuse;\n";
    // ops: 0=Disable 1=SelectArg1 2=SelectArg2 3=Modulate 4=Modulate2x 5=Add 6=AddSmooth 7=BlendTexAlpha
    // args: 0=Diffuse 1=Current 2=Texture 3=TFactor 4=Specular
    for (int i = 0; i < NST; ++i) {
        std::string n = std::to_string(i);
        std::string tex = "texture(uTex" + n + ", tc(SC_TC" + n + "))";
        s += "    if (SC_STAGES > " + n + " && !(SC_COP" + n + " == 0 && SC_AOP" + n + " == 0)) {\n";
        for (int a = 0; a < 4; ++a) {  // cA1 cA2 aA1 aA2
            const char* nm[4] = { "cA1", "cA2", "aA1", "aA2" };
            const char* sc[4] = { "SC_CA1", "SC_CA2", "SC_AA1", "SC_AA2" };
            bool alpha = a >= 2;
            std::string ty = alpha ? "float" : "vec3";
            std::string comp = alpha ? ".a" : ".rgb";
            s += "        " + ty + " " + nm[a] + n + ";\n";
            s += "        switch (" + std::string(sc[a]) + n + ") {\n";
            s += "        case 0: " + std::string(nm[a]) + n + " = vDiffuse" + comp + "; break;\n";
            s += "        case 1: " + std::string(nm[a]) + n + " = current" + comp + "; break;\n";
            s += "        case 2: " + std::string(nm[a]) + n + " = " + tex + comp + "; break;\n";
            s += "        case 3: " + std::string(nm[a]) + n + " = ubo.uTextureFactor" + comp + "; break;\n";
            s += "        case 4: " + std::string(nm[a]) + n + " = vSpecular" + comp + "; break;\n";
            s += "        default: " + std::string(nm[a]) + n + " = " + (alpha ? "1.0" : "vec3(1.0)") + ";\n        }\n";
        }
        s += "        switch (SC_COP" + n + ") {\n"
             "        case 1: current.rgb = cA1" + n + "; break;\n"
             "        case 2: current.rgb = cA2" + n + "; break;\n"
             "        case 3: current.rgb = cA1" + n + " * cA2" + n + "; break;\n"
             "        case 4: current.rgb = clamp(cA1" + n + " * cA2" + n + " * 2.0, 0.0, 1.0); break;\n"
             "        case 5: current.rgb = clamp(cA1" + n + " + cA2" + n + ", 0.0, 1.0); break;\n"
             "        case 6: current.rgb = clamp(cA1" + n + " + cA2" + n + " - cA1" + n + " * cA2" + n + ", 0.0, 1.0); break;\n"
             "        case 7: current.rgb = mix(cA2" + n + ", cA1" + n + ", " + tex + ".a); break;\n"
             "        }\n";
        s += "        switch (SC_AOP" + n + ") {\n"
             "        case 1: current.a = aA1" + n + "; break;\n"
             "        case 2: current.a = aA2" + n + "; break;\n"
             "        case 3: current.a = aA1" + n + " * aA2" + n + "; break;\n"
             "        case 4: current.a = clamp(aA1" + n + " * aA2" + n + " * 2.0, 0.0, 1.0); break;\n"
             "        case 5: current.a = clamp(aA1" + n + " + aA2" + n + ", 0.0, 1.0); break;\n"
             "        case 7: current.a = mix(aA2" + n + ", aA1" + n + ", " + tex + ".a); break;\n"
             "        }\n";
        s += "    }\n";
    }
    // alpha test: 0=Never 1=Less 2=Equal 3=LEqual 4=Greater 5=NotEqual 6=GEqual 8=off
    s += "    switch (SC_AFUNC) {\n"
         "    case 0: discard;\n"
         "    case 1: if (current.a >= SC_AREF) discard; break;\n"
         "    case 2: if (abs(current.a - SC_AREF) > 0.001) discard; break;\n"
         "    case 3: if (current.a > SC_AREF) discard; break;\n"
         "    case 4: if (current.a <= SC_AREF) discard; break;\n"
         "    case 5: if (abs(current.a - SC_AREF) <= 0.001) discard; break;\n"
         "    case 6: if (current.a < SC_AREF) discard; break;\n"
         "    }\n";
    s += "    if (SC_FOG != 0) current.rgb = mix(ubo.uFogColor.rgb, current.rgb, vFogFactor);\n";
    s += "    if (SC_GRAY != 0) current.rgb = vec3(dot(current.rgb, vec3(0.299, 0.587, 0.114)));\n";
    s += "    FragColor = current;\n}\n";
    return s;
}

// Baseline: a small specialized module, the shape today's generator emits (stage0 modulate).
static const char* kSmallFrag = R"(#version 450
layout(std140, set=0, binding=0) uniform Constants { vec4 uTextureFactor; vec4 uFogColor; } ubo;
layout(set=0, binding=1) uniform sampler2D uTex0;
layout(location=0) in vec4 vDiffuse;
layout(location=1) in vec4 vSpecular;
layout(location=2) in vec4 vTexCoord0;
layout(location=3) in vec4 vTexCoord1;
layout(location=4) in vec4 vTexCoord2;
layout(location=5) in vec4 vTexCoord3;
layout(location=6) in float vFogFactor;
layout(location=0) out vec4 FragColor;
void main() {
    vec4 current = vDiffuse;
    current.rgb = texture(uTex0, vTexCoord0.xy).rgb * vDiffuse.rgb;
    current.a = texture(uTex0, vTexCoord0.xy).a * vDiffuse.a;
    FragColor = current;
}
)";

// ---------------------------------------------------------------------------
// Per-device harness
// ---------------------------------------------------------------------------
struct Dev {
    VkPhysicalDevice phys{};
    VkDevice dev{};
    VkQueue queue{};
    uint32_t qfam = 0;
    VkCommandPool pool{};
    VkRenderPass rp{};
    VkDescriptorSetLayout dsl{};
    VkPipelineLayout plin{};
    bool hasExecProps = false;
    PFN_vkGetPipelineExecutablePropertiesKHR pGetProps{};
    PFN_vkGetPipelineExecutableInternalRepresentationsKHR pGetIR{};
};

static uint32_t FindMem(VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

static bool MakeBuffer(Dev& d, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buf, VkDeviceMemory& mem, void** mapped) {
    VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO }; bi.size = size; bi.usage = usage;
    if (vkCreateBuffer(d.dev, &bi, nullptr, &buf) != VK_SUCCESS) return false;
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(d.dev, buf, &mr);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO }; ai.allocationSize = mr.size;
    ai.memoryTypeIndex = FindMem(d.phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX) return false;
    if (vkAllocateMemory(d.dev, &ai, nullptr, &mem) != VK_SUCCESS) return false;
    vkBindBufferMemory(d.dev, buf, mem, 0);
    if (mapped) vkMapMemory(d.dev, mem, 0, size, 0, mapped);
    return true;
}

static VkShaderModule Mod(Dev& d, const std::vector<uint32_t>& spv) {
    VkShaderModuleCreateInfo ci{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    ci.codeSize = spv.size() * 4; ci.pCode = spv.data();
    VkShaderModule m = VK_NULL_HANDLE; vkCreateShaderModule(d.dev, &ci, nullptr, &m); return m;
}

// Build a graphics pipeline; vertex input configurable, optional spec info on the FS, optional flags.
static VkPipeline MakePipe(Dev& d, VkShaderModule vs, VkShaderModule fs,
                           const VkVertexInputBindingDescription* binds, uint32_t nbinds,
                           const VkVertexInputAttributeDescription* attrs, uint32_t nattrs,
                           const VkSpecializationInfo* spec, VkPipelineCreateFlags flags,
                           VkPipelineCache cache) {
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }; st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;   st[0].module = vs; st[0].pName = "main";
    st[1] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }; st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main";
    st[1].pSpecializationInfo = spec;
    VkPipelineVertexInputStateCreateInfo vin{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vin.vertexBindingDescriptionCount = nbinds; vin.pVertexBindingDescriptions = binds;
    vin.vertexAttributeDescriptionCount = nattrs; vin.pVertexAttributeDescriptions = attrs;
    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo dss{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    VkPipelineColorBlendAttachmentState cba{}; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gp{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gp.flags = flags;
    gp.stageCount = 2; gp.pStages = st;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &dss;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dy;
    gp.layout = d.plin; gp.renderPass = d.rp; gp.subpass = 0;
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(d.dev, cache, 1, &gp, nullptr, &p);
    if (r != VK_SUCCESS) printf("  vkCreateGraphicsPipelines failed (%d)\n", (int)r);
    return p;
}

// CHECK 1: draw a fullscreen triangle, color attribute from a stride-0 binding; read back.
static void Check1_ZeroStride(Dev& d, VkShaderModule vs, VkShaderModule fs) {
    printf("CHECK 1 — zero-stride vertex binding, inputRate=VERTEX:\n");
    // pos buffer: fullscreen triangle
    float pos[12] = { -1,-1,0,1,  3,-1,0,1,  -1,3,0,1 };
    float col[4]  = { 0.25f, 0.5f, 0.75f, 1.0f };
    VkBuffer posB{}, colB{}, rdB{}; VkDeviceMemory posM{}, colM{}, rdM{};
    void *posP{}, *colP{}, *rdP{};
    MakeBuffer(d, sizeof(pos), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, posB, posM, &posP);
    MakeBuffer(d, sizeof(col), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, colB, colM, &colP);
    MakeBuffer(d, 4 * 16 * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, rdB, rdM, &rdP);
    memcpy(posP, pos, sizeof(pos)); memcpy(colP, col, sizeof(col));

    // offscreen 16x16 RGBA8
    VkImageCreateInfo ici{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ici.imageType = VK_IMAGE_TYPE_2D; ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = { 16, 16, 1 }; ici.mipLevels = 1; ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT; ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImage img{}; vkCreateImage(d.dev, &ici, nullptr, &img);
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(d.dev, img, &mr);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO }; ai.allocationSize = mr.size;
    ai.memoryTypeIndex = FindMem(d.phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory imgM{}; vkAllocateMemory(d.dev, &ai, nullptr, &imgM); vkBindImageMemory(d.dev, img, imgM, 0);
    VkImageViewCreateInfo vci{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vci.image = img; vci.viewType = VK_IMAGE_VIEW_TYPE_2D; vci.format = ici.format;
    vci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImageView view{}; vkCreateImageView(d.dev, &vci, nullptr, &view);
    VkFramebufferCreateInfo fci{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fci.renderPass = d.rp; fci.attachmentCount = 1; fci.pAttachments = &view;
    fci.width = 16; fci.height = 16; fci.layers = 1;
    VkFramebuffer fb{}; vkCreateFramebuffer(d.dev, &fci, nullptr, &fb);

    // THE binding under test: binding 1 has stride = 0.
    VkVertexInputBindingDescription binds[2] = {
        { 0, 16, VK_VERTEX_INPUT_RATE_VERTEX },
        { 1, 0,  VK_VERTEX_INPUT_RATE_VERTEX },   // stride 0 — every vertex reads bytes [0,16)
    };
    VkVertexInputAttributeDescription attrs[2] = {
        { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
        { 2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
    };
    VkPipeline pipe = MakePipe(d, vs, fs, binds, 2, attrs, 2, nullptr, 0, VK_NULL_HANDLE);
    if (!pipe) { printf("  RESULT: FAIL (pipeline creation)\n"); return; }

    VkCommandBufferAllocateInfo cai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cai.commandPool = d.pool; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount = 1;
    VkCommandBuffer cmd{}; vkAllocateCommandBuffers(d.dev, &cai, &cmd);
    VkCommandBufferBeginInfo cbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    vkBeginCommandBuffer(cmd, &cbi);
    VkClearValue clear{}; clear.color = { { 0, 0, 0, 0 } };
    VkRenderPassBeginInfo rbi{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rbi.renderPass = d.rp; rbi.framebuffer = fb; rbi.renderArea = { { 0, 0 }, { 16, 16 } };
    rbi.clearValueCount = 1; rbi.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vpt{ 0, 0, 16, 16, 0, 1 }; VkRect2D sc{ { 0, 0 }, { 16, 16 } };
    vkCmdSetViewport(cmd, 0, 1, &vpt); vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VkBuffer vbs[2] = { posB, colB }; VkDeviceSize offs[2] = { 0, 0 };
    vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
    VkBufferImageCopy bic{}; bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    bic.imageExtent = { 16, 16, 1 };
    vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rdB, 1, &bic);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO }; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence{}; vkCreateFence(d.dev, &fi, nullptr, &fence);
    vkQueueSubmit(d.queue, 1, &si, fence);
    vkWaitForFences(d.dev, 1, &fence, VK_TRUE, UINT64_MAX);

    const uint8_t* px = (const uint8_t*)rdP;
    uint8_t want[4] = { 64, 128, 191, 255 };
    bool allSame = true, valueOK = true;
    for (int p = 0; p < 16 * 16; ++p)
        for (int c = 0; c < 4; ++c) {
            if (px[p * 4 + c] != px[c]) allSame = false;
            int diff = (int)px[p * 4 + c] - (int)want[c];
            if (diff < -1 || diff > 1) valueOK = false;
        }
    printf("  pixel[0] = %u,%u,%u,%u (want ~64,128,191,255)  uniform=%s  value=%s\n",
           px[0], px[1], px[2], px[3], allSame ? "yes" : "NO", valueOK ? "OK" : "WRONG");
    printf("  RESULT: %s\n", (allSame && valueOK) ? "PASS" : "FAIL");

    vkDestroyFence(d.dev, fence, nullptr);
    vkFreeCommandBuffers(d.dev, d.pool, 1, &cmd);
    vkDestroyPipeline(d.dev, pipe, nullptr);
    vkDestroyFramebuffer(d.dev, fb, nullptr);
    vkDestroyImageView(d.dev, view, nullptr);
    vkDestroyImage(d.dev, img, nullptr); vkFreeMemory(d.dev, imgM, nullptr);
    vkDestroyBuffer(d.dev, posB, nullptr); vkFreeMemory(d.dev, posM, nullptr);
    vkDestroyBuffer(d.dev, colB, nullptr); vkFreeMemory(d.dev, colM, nullptr);
    vkDestroyBuffer(d.dev, rdB, nullptr); vkFreeMemory(d.dev, rdM, nullptr);
}

struct SpecSet {
    const char* name;
    int stages;
    // per stage: cop ca1 ca2 aop aa1 aa2 tc
    int st[8][7];
    int fog = 0, afunc = 8, gray = 0;
    float aref = 0.376471f;
    int expectedSamples;   // distinct live texture args (RADV may still CSE same-coord samples)
};

static void FillSpec(const SpecSet& s, std::vector<VkSpecializationMapEntry>& entries, std::vector<uint8_t>& data) {
    auto add = [&](uint32_t id, const void* v, size_t n) {
        VkSpecializationMapEntry e{ id, (uint32_t)data.size(), n };
        entries.push_back(e);
        data.insert(data.end(), (const uint8_t*)v, (const uint8_t*)v + n);
    };
    int32_t v;
    v = s.stages; add(0, &v, 4);
    v = s.fog;    add(5, &v, 4);
    v = s.afunc;  add(6, &v, 4);
    add(7, &s.aref, 4);
    v = s.gray;   add(8, &v, 4);
    for (int i = 0; i < 8; ++i) {
        v = s.st[i][0]; add(16 + i, &v, 4);
        v = s.st[i][1]; add(24 + i, &v, 4);
        v = s.st[i][2]; add(32 + i, &v, 4);
        v = s.st[i][3]; add(40 + i, &v, 4);
        v = s.st[i][4]; add(48 + i, &v, 4);
        v = s.st[i][5]; add(56 + i, &v, 4);
        v = s.st[i][6]; add(64 + i, &v, 4);
    }
}

// CHECK 2: create the big module with a 1-texture spec set + capture IR; grep for sample ops.
static void Check2_Folding(Dev& d, VkShaderModule vs, VkShaderModule fsBig, const SpecSet& s, const char* dumpPath) {
    printf("CHECK 2 — spec-constant folding (spec set '%s', expect %d live texture arg(s)):\n", s.name, s.expectedSamples);
    if (!d.hasExecProps) { printf("  SKIP: VK_KHR_pipeline_executable_properties not supported\n"); return; }
    std::vector<VkSpecializationMapEntry> entries; std::vector<uint8_t> data;
    FillSpec(s, entries, data);
    VkSpecializationInfo si{ (uint32_t)entries.size(), entries.data(), data.size(), data.data() };
    VkVertexInputBindingDescription bind{ 0, 16, VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription attr{ 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 };
    VkPipeline pipe = MakePipe(d, vs, fsBig, &bind, 1, &attr, 1, &si,
                               VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR, VK_NULL_HANDLE);
    if (!pipe) { printf("  RESULT: FAIL (pipeline creation)\n"); return; }

    VkPipelineInfoKHR pi{ VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR }; pi.pipeline = pipe;
    uint32_t nexe = 0; d.pGetProps(d.dev, &pi, &nexe, nullptr);
    std::vector<VkPipelineExecutablePropertiesKHR> props(nexe);
    for (auto& p : props) p.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR;
    d.pGetProps(d.dev, &pi, &nexe, props.data());
    FILE* dump = dumpPath ? fopen(dumpPath, "w") : nullptr;
    for (uint32_t e = 0; e < nexe; ++e) {
        if (!(props[e].stages & VK_SHADER_STAGE_FRAGMENT_BIT)) continue;
        VkPipelineExecutableInfoKHR ei{ VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR };
        ei.pipeline = pipe; ei.executableIndex = e;
        uint32_t nir = 0; d.pGetIR(d.dev, &ei, &nir, nullptr);
        std::vector<VkPipelineExecutableInternalRepresentationKHR> irs(nir);
        for (auto& r : irs) r.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INTERNAL_REPRESENTATION_KHR;
        d.pGetIR(d.dev, &ei, &nir, irs.data());          // sizes
        std::vector<std::vector<char>> bufs(nir);
        for (uint32_t r = 0; r < nir; ++r) { bufs[r].resize(irs[r].dataSize); irs[r].pData = bufs[r].data(); }
        d.pGetIR(d.dev, &ei, &nir, irs.data());          // data
        for (uint32_t r = 0; r < nir; ++r) {
            if (!irs[r].isText) continue;
            std::string text(bufs[r].data(), bufs[r].size());
            int samples = 0, loads = 0;
            for (size_t pos = 0; (pos = text.find("image_sample", pos)) != std::string::npos; ++pos) ++samples;
            for (size_t pos = 0; (pos = text.find("llvm", pos)) != std::string::npos; ++pos) ++loads;
            printf("  FS IR '%s' (%s): %zu bytes, image_sample count = %d\n",
                   irs[r].name, props[e].name, bufs[r].size(), samples);
            if (dump) fprintf(dump, "==== executable '%s' IR '%s' ====\n%s\n", props[e].name, irs[r].name, text.c_str());
        }
    }
    if (dump) { fclose(dump); printf("  full IR dumped to %s\n", dumpPath); }
    vkDestroyPipeline(d.dev, pipe, nullptr);
}

// CHECK 3: pipeline-creation timing, big module (several spec sets) vs small specialized module.
static void Check3_Cost(Dev& d, VkShaderModule vs, VkShaderModule fsBig, VkShaderModule fsSmall,
                        const std::vector<SpecSet>& sets) {
    printf("CHECK 3 — vkCreateGraphicsPipelines cost:\n");
    VkVertexInputBindingDescription bind{ 0, 16, VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription attr{ 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 };
    VkPipelineCacheCreateInfo pcc{ VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    VkPipelineCache cache{}; vkCreatePipelineCache(d.dev, &pcc, nullptr, &cache);

    auto timeOne = [&](VkShaderModule fs, const VkSpecializationInfo* si, const char* label) {
        auto t0 = std::chrono::steady_clock::now();
        VkPipeline p = MakePipe(d, vs, fs, &bind, 1, &attr, 1, si, 0, cache);
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        printf("  %-28s %7.3f ms\n", label, ms);
        if (p) vkDestroyPipeline(d.dev, p, nullptr);
        return ms;
    };

    timeOne(fsSmall, nullptr, "small specialized (baseline)");
    timeOne(fsSmall, nullptr, "small specialized (again)");
    for (const auto& s : sets) {
        std::vector<VkSpecializationMapEntry> entries; std::vector<uint8_t> data;
        FillSpec(s, entries, data);
        VkSpecializationInfo si{ (uint32_t)entries.size(), entries.data(), data.size(), data.data() };
        std::string label = std::string("big ff.frag  '") + s.name + "'";
        timeOne(fsBig, &si, label.c_str());
    }
    vkDestroyPipelineCache(d.dev, cache, nullptr);
}

int main() {
    // ---- instance with validation ----
    const char* layers[] = { "VK_LAYER_KHRONOS_validation" };
    const char* exts[] = { VK_EXT_DEBUG_UTILS_EXTENSION_NAME };
    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "spv_crosscheck"; app.apiVersion = VK_API_VERSION_1_1;
    const bool noval = getenv("NOVAL") != nullptr;   // NOVAL=1: no validation layer (clean timing runs)
    VkInstanceCreateInfo ici{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ici.pApplicationInfo = &app;
    if (!noval) {
        ici.enabledLayerCount = 1; ici.ppEnabledLayerNames = layers;
        ici.enabledExtensionCount = 1; ici.ppEnabledExtensionNames = exts;
    }
    VkInstance inst{};
    if (vkCreateInstance(&ici, nullptr, &inst) != VK_SUCCESS) { printf("no instance\n"); return 1; }
    VkDebugUtilsMessengerEXT dbg{};
    if (!noval) {
        auto pCreateDbg = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT dci{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
        dci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
        dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
        dci.pfnUserCallback = DebugCB;
        pCreateDbg(inst, &dci, nullptr, &dbg);
    }

    // ---- shaders (SPIR-V shared across devices) ----
    std::string bigSrc = BigFFFrag();
    printf("big ff.frag GLSL: %zu bytes\n", bigSrc.size());
    auto zsVspv = Compile(kZsVert, shaderc_vertex_shader, "zs.vert");
    auto zsFspv = Compile(kZsFrag, shaderc_fragment_shader, "zs.frag");
    auto ffVspv = Compile(kFFVert, shaderc_vertex_shader, "ff.vert");
    auto bigSpv = Compile(bigSrc, shaderc_fragment_shader, "ff.frag");
    auto smallSpv = Compile(kSmallFrag, shaderc_fragment_shader, "small.frag");
    if (zsVspv.empty() || zsFspv.empty() || ffVspv.empty() || bigSpv.empty() || smallSpv.empty()) return 1;
    printf("big ff.frag SPIR-V: %zu bytes; small: %zu bytes\n\n", bigSpv.size() * 4, smallSpv.size() * 4);

    // ---- spec sets ----
    SpecSet setMod1{ "1 stage modulate tex*diffuse", 1,
        { {3,2,0,3,2,0,0}, {}, {}, {}, {}, {}, {}, {} }, 0, 8, 0, 0.376471f, 1 };
    SpecSet setTerrain{ "2 stages + texgen-ish + atest", 2,
        { {3,2,0,3,2,0,0}, {3,2,1,2,2,1,1}, {}, {}, {}, {}, {}, {} }, 0, 6, 0, 0.376471f, 2 };
    SpecSet setUnlit{ "0 stages passthrough", 0,
        { {}, {}, {}, {}, {}, {}, {}, {} }, 0, 8, 0, 0.376471f, 0 };
    SpecSet setHeavy{ "8 stages all sampling", 8,
        { {3,2,1,3,2,1,0}, {3,2,1,3,2,1,1}, {3,2,1,3,2,1,2}, {3,2,1,3,2,1,3},
          {3,2,1,3,2,1,0}, {3,2,1,3,2,1,1}, {3,2,1,3,2,1,2}, {3,2,1,3,2,1,3} }, 1, 6, 1, 0.5f, 8 };

    // ---- devices ----
    uint32_t nphys = 0; vkEnumeratePhysicalDevices(inst, &nphys, nullptr);
    std::vector<VkPhysicalDevice> phys(nphys);
    vkEnumeratePhysicalDevices(inst, &nphys, phys.data());
    for (uint32_t pi = 0; pi < nphys; ++pi) {
        VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(phys[pi], &pp);
        printf("=================================================================\n");
        printf("DEVICE %u: %s (driver %u.%u.%u)\n", pi, pp.deviceName,
               VK_VERSION_MAJOR(pp.driverVersion), VK_VERSION_MINOR(pp.driverVersion), VK_VERSION_PATCH(pp.driverVersion));
        printf("=================================================================\n");
        Dev d{}; d.phys = phys[pi];

        uint32_t nq = 0; vkGetPhysicalDeviceQueueFamilyProperties(d.phys, &nq, nullptr);
        std::vector<VkQueueFamilyProperties> qf(nq);
        vkGetPhysicalDeviceQueueFamilyProperties(d.phys, &nq, qf.data());
        for (uint32_t i = 0; i < nq; ++i) if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { d.qfam = i; break; }

        uint32_t next = 0; vkEnumerateDeviceExtensionProperties(d.phys, nullptr, &next, nullptr);
        std::vector<VkExtensionProperties> extp(next);
        vkEnumerateDeviceExtensionProperties(d.phys, nullptr, &next, extp.data());
        for (auto& e : extp) if (!strcmp(e.extensionName, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME)) d.hasExecProps = true;

        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
        qci.queueFamilyIndex = d.qfam; qci.queueCount = 1; qci.pQueuePriorities = &prio;
        VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pef{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR };
        pef.pipelineExecutableInfo = VK_TRUE;
        VkDeviceCreateInfo dcik{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
        dcik.queueCreateInfoCount = 1; dcik.pQueueCreateInfos = &qci;
        const char* dexts[1] = { VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME };
        if (d.hasExecProps) { dcik.enabledExtensionCount = 1; dcik.ppEnabledExtensionNames = dexts; dcik.pNext = &pef; }
        if (vkCreateDevice(d.phys, &dcik, nullptr, &d.dev) != VK_SUCCESS) { printf("  no device, skipping\n"); continue; }
        vkGetDeviceQueue(d.dev, d.qfam, 0, &d.queue);
        if (d.hasExecProps) {
            d.pGetProps = (PFN_vkGetPipelineExecutablePropertiesKHR)vkGetDeviceProcAddr(d.dev, "vkGetPipelineExecutablePropertiesKHR");
            d.pGetIR = (PFN_vkGetPipelineExecutableInternalRepresentationsKHR)vkGetDeviceProcAddr(d.dev, "vkGetPipelineExecutableInternalRepresentationsKHR");
        }

        VkCommandPoolCreateInfo cpi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        cpi.queueFamilyIndex = d.qfam;
        vkCreateCommandPool(d.dev, &cpi, nullptr, &d.pool);

        // render pass: one RGBA8 attachment -> TRANSFER_SRC
        VkAttachmentDescription at{};
        at.format = VK_FORMAT_R8G8B8A8_UNORM; at.samples = VK_SAMPLE_COUNT_1_BIT;
        at.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        at.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; at.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference ar{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sp{}; sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sp.colorAttachmentCount = 1; sp.pColorAttachments = &ar;
        VkRenderPassCreateInfo rci{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rci.attachmentCount = 1; rci.pAttachments = &at; rci.subpassCount = 1; rci.pSubpasses = &sp;
        vkCreateRenderPass(d.dev, &rci, nullptr, &d.rp);

        // descriptor set layout: game-shaped (UBO + 8 samplers is what the FS declares)
        VkDescriptorSetLayoutBinding binds[9];
        binds[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        for (uint32_t i = 0; i < 8; ++i) binds[i + 1] = { i + 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dslci{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        dslci.bindingCount = 9; dslci.pBindings = binds;
        vkCreateDescriptorSetLayout(d.dev, &dslci, nullptr, &d.dsl);
        VkPipelineLayoutCreateInfo plci{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        plci.setLayoutCount = 1; plci.pSetLayouts = &d.dsl;
        vkCreatePipelineLayout(d.dev, &plci, nullptr, &d.plin);

        VkShaderModule zsV = Mod(d, zsVspv), zsF = Mod(d, zsFspv);
        VkShaderModule ffV = Mod(d, ffVspv), ffBig = Mod(d, bigSpv), ffSmall = Mod(d, smallSpv);

        int errBefore = g_valErrors, wrnBefore = g_valWarnings;
        Check1_ZeroStride(d, zsV, zsF);
        printf("  validation during check 1: %d errors, %d warnings\n\n",
               g_valErrors - errBefore, g_valWarnings - wrnBefore);

        char dumpPath[256];
        snprintf(dumpPath, sizeof(dumpPath), "ir_dev%u_mod1.txt", pi);
        Check2_Folding(d, ffV, ffBig, setMod1, dumpPath);
        snprintf(dumpPath, sizeof(dumpPath), "ir_dev%u_terrain.txt", pi);
        Check2_Folding(d, ffV, ffBig, setTerrain, dumpPath);
        printf("\n");
        Check3_Cost(d, ffV, ffBig, ffSmall, { setUnlit, setMod1, setTerrain, setHeavy });

        // CHECK 3b — how pipeline cost scales with module size (per-stage-count modules).
        printf("\nCHECK 3b — per-stage-count module cost (spec set fills all stages of the module):\n");
        {
            VkVertexInputBindingDescription bind{ 0, 16, VK_VERTEX_INPUT_RATE_VERTEX };
            VkVertexInputAttributeDescription attr{ 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 };
            VkPipelineCacheCreateInfo pcc{ VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
            VkPipelineCache cache{}; vkCreatePipelineCache(d.dev, &pcc, nullptr, &cache);
            for (int nst : { 0, 1, 2, 3, 4, 8 }) {
                auto spv = Compile(BigFFFrag(nst), shaderc_fragment_shader, "ffN.frag");
                if (spv.empty()) continue;
                VkShaderModule m = Mod(d, spv);
                SpecSet s{ "", nst, {}, 0, 8, 0, 0.376471f, nst };
                for (int i = 0; i < nst; ++i) { int v[7] = { 3,2,1,3,2,1,i % 4 }; memcpy(s.st[i], v, sizeof(v)); }
                std::vector<VkSpecializationMapEntry> entries; std::vector<uint8_t> data;
                FillSpec(s, entries, data);
                VkSpecializationInfo si{ (uint32_t)entries.size(), entries.data(), data.size(), data.data() };
                // two different spec sets per module: second create shows the per-spec (cache-miss) cost
                auto t0 = std::chrono::steady_clock::now();
                VkPipeline p1 = MakePipe(d, ffV, m, &bind, 1, &attr, 1, &si, 0, cache);
                auto t1 = std::chrono::steady_clock::now();
                s.fog = 1;   // different spec value -> different pipeline
                std::vector<VkSpecializationMapEntry> e2; std::vector<uint8_t> d2;
                FillSpec(s, e2, d2);
                VkSpecializationInfo si2{ (uint32_t)e2.size(), e2.data(), d2.size(), d2.data() };
                auto t2 = std::chrono::steady_clock::now();
                VkPipeline p2 = MakePipe(d, ffV, m, &bind, 1, &attr, 1, &si2, 0, cache);
                auto t3 = std::chrono::steady_clock::now();
                printf("  %d-stage module: spirv=%6zuB  create#1 %7.3f ms  create#2 %7.3f ms\n", nst, spv.size() * 4,
                       std::chrono::duration<double, std::milli>(t1 - t0).count(),
                       std::chrono::duration<double, std::milli>(t3 - t2).count());
                if (p1) vkDestroyPipeline(d.dev, p1, nullptr);
                if (p2) vkDestroyPipeline(d.dev, p2, nullptr);
                vkDestroyShaderModule(d.dev, m, nullptr);
            }
            vkDestroyPipelineCache(d.dev, cache, nullptr);
        }
        printf("\n  validation total so far: %d errors, %d warnings\n\n", g_valErrors, g_valWarnings);

        vkDestroyShaderModule(d.dev, zsV, nullptr); vkDestroyShaderModule(d.dev, zsF, nullptr);
        vkDestroyShaderModule(d.dev, ffV, nullptr); vkDestroyShaderModule(d.dev, ffBig, nullptr);
        vkDestroyShaderModule(d.dev, ffSmall, nullptr);
        vkDestroyPipelineLayout(d.dev, d.plin, nullptr);
        vkDestroyDescriptorSetLayout(d.dev, d.dsl, nullptr);
        vkDestroyRenderPass(d.dev, d.rp, nullptr);
        vkDestroyCommandPool(d.dev, d.pool, nullptr);
        vkDestroyDevice(d.dev, nullptr);
    }

    printf("=================================================================\n");
    printf("TOTAL validation: %d errors, %d warnings\n", g_valErrors, g_valWarnings);
    if (dbg) {
        auto pDestroyDbg = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkDestroyDebugUtilsMessengerEXT");
        pDestroyDbg(inst, dbg, nullptr);
    }
    vkDestroyInstance(inst, nullptr);
    return g_valErrors ? 2 : 0;
}
