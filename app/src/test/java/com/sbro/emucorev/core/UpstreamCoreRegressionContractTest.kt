package com.sbro.emucorev.core

import java.nio.file.Files
import java.nio.file.Path
import kotlin.io.path.readText
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class UpstreamCoreRegressionContractTest {
    private val app = sequenceOf(Path.of(System.getProperty("user.dir")), Path.of(System.getProperty("user.dir"), "app"))
        .first { Files.isDirectory(it.resolve("src/main")) }

    private fun native(path: String) = app.resolve("src/main/cpp/emucorev/ECV/ECV/$path").readText()

    @Test fun invalidNgsPatchIsResolvedThroughOwnedVoicesBeforeDereference() {
        val source = native("modules/SceNgsUser/SceNgs.cpp")
        val remove = source.substringAfter("EXPORT(int, sceNgsPatchRemoveRouting").substringBefore("EXPORT(int, sceNgsRackGetRequiredMemorySize")
        assertTrue(source.contains("static ngs::Voice *find_patch_source_voice"))
        assertTrue(remove.contains("find_patch_source_voice(emuenv.ngs, emuenv.mem, patch)"))
        assertFalse(remove.contains("patch.get(emuenv.mem)->source"))
    }

    @Test fun gxmFinishRejectsForeignContextsBeforeRendererDereference() {
        val finish = native("modules/SceGxm/SceGxm.cpp")
            .substringAfter("EXPORT(int, sceGxmFinish")
            .substringBefore("EXPORT(SceGxmPassType")
        assertTrue(finish.contains("const auto immediate_context = emuenv.gxm.immediate_contexts.find(context)"))
        assertTrue(finish.contains("immediate_context == emuenv.gxm.immediate_contexts.end()"))
        assertTrue(finish.contains("immediate_context->second != context_addr"))
        assertTrue(finish.contains("context->state.type != SCE_GXM_CONTEXT_TYPE_IMMEDIATE"))
        assertTrue(finish.contains("if (!renderer_context)"))
        assertTrue(finish.indexOf("if (!renderer_context)") < finish.indexOf("renderer::finish"))
    }

    @Test fun selfLoaderUsesSelfSegmentInfoAndJpegAcceptsBgra() {
        val self = native("kernel/src/load_self.cpp")
        val loop = self.substringAfter("for (Elf_Half seg_index").substringBefore("const auto uncompress_segment")
        assertTrue(loop.contains("image_bytes + seg_infos[seg_index].offset"))
        assertFalse(loop.contains("self_header.header_len + seg_header.p_offset"))

        val jpeg = native("modules/SceJpegEnc/SceJpegEncUser.cpp")
        assertTrue(jpeg.contains("case SCE_JPEGENC_PIXEL_BGRA8888:"))
        assertTrue(jpeg.contains("color_space, is_bgra, inPitch"))
        assertTrue(native("codec/src/mjpeg.cpp").contains("is_bgra ? AV_PIX_FMT_BGRA : AV_PIX_FMT_RGBA"))
    }

    @Test fun selectedPlusShaderFixesDoNotChangeGlobalRendererDefaults() {
        val ialu = native("shader/src/translator/ialu.cpp")
        for (function in listOf("i8mad(", "i16mad(")) {
            val body = ialu.substringAfter("USSETranslatorVisitor::$function").substringBefore("return true;")
            assertTrue(body.contains("set_repeat_multiplier(1, 1, 1, 1)"))
            assertTrue(body.contains("reset_repeat_multiplier()"))
        }

        val data = native("shader/src/translator/data.cpp")
        assertTrue(data.contains("const std::vector<spv::Id> conditions(result_components, cond_result)"))
        val renderer = native("renderer/src/vulkan/renderer.cpp")
        // the memory mapping method is a user setting again ("memory-mapping", page table by default); a save state's recorded
        // method overrides it, the driver capabilities limit it, and a vendor id never picks it
        assertTrue(native("config/include/config/config.h").contains("code(std::string, \"memory-mapping\", \"page-table\", memory_mapping)"))
        val selection = renderer.substringAfter("static void select_mapping_method(VKState &s, const Config &cfg) {")
            .substringBefore("// B168:")
        assertTrue(selection.contains("const int runtime_override = cfg.current_config.memory_mapping_override;"))
        assertTrue(selection.contains("const int requested = runtime_override >= 0 ? runtime_override : configured_mapping_method(cfg.current_config.memory_mapping);"))
        val choice = selection.substringAfter("const int chosen = ").substringBefore("publish_gpu_paths(s);")
        assertTrue(selection.contains("s.zero_copy_verdict == ZeroCopyVerdict::Pass && (zero_copy_mapping_default || s.gpu_forced.zero_copy)"))
        assertTrue(choice.contains("choose_mapping_method(usable_mask, requested, zero_copy_selectable, s.gpu_forced)"))
        assertFalse(choice.contains("vendorID"))
        assertTrue(renderer.contains("select_mapping_method(*this, cfg);"))
    }
}
