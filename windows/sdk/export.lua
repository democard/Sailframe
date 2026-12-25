-- Reuse the exact upstream dependency graph, including the custom libnice build.
set_policy("network.mode", "private")
local source = os.getenv("SAILFRAME_MINIRTC_SOURCE")

rule("sailframe.tls")
    on_load(function(target)
        if target:name() == "ws" then
            target:remove("files", path.join(source, "src/ws/ws_client.cpp"))
            target:add("files", "ws_client.cpp")
        elseif target:name() == "qos" then
            target:remove("files", path.join(source, "src/qos/loss_based_bwe_v2.cc"))
            target:remove("files", path.join(source, "src/qos/congestion_control.cpp"))
            target:remove("files", path.join(source, "src/qos/probe_controller.cc"))
            target:remove("files", path.join(source, "src/qos/aimd_rate_control.cc"))
            target:remove("files", path.join(source, "src/qos/frame_dropper.cc"))
            target:remove("files", path.join(source, "src/qos/nack_requester.cc"))
            target:add("files", "loss_based_bwe_v2.cc", "congestion_control.cpp", "probe_controller.cc", "aimd_rate_control.cc", "frame_dropper.cc", "nack_requester.cc")
        elseif target:name() == "fec" then
            target:remove("files", path.join(source, "src/fec/fec_adaptation_controller.cpp"))
            target:add("files", "fec_adaptation_controller.cpp")
        elseif target:name() == "media" then
            target:remove("files", path.join(source, "src/media/resolution_adapter/resolution_adapter.cpp"))
            target:remove("files", path.join(source, "src/media/video/encode/nvcodec/nvidia_video_encoder.cpp"))
            target:add("files", "resolution_adapter.cpp", "nvidia_video_encoder.cpp")
        elseif target:name() == "transport" then
            target:remove("files", path.join(source, "src/transport/ice_transport_controller.cpp"))
            target:remove("files", path.join(source, "src/transport/channel/rtp_video_receiver.cpp"))
            target:add("files", "ice_transport_controller.cpp", "rtp_video_receiver.cpp")
        elseif target:name() == "ice" then
            target:remove("files", path.join(source, "src/ice/ice_agent.cpp"))
            target:add("files", "ice_agent.cpp")
        end
    end)
rule_end()

add_rules("sailframe.tls")
includes(source)

target("sailframe_sdk")
    set_kind("phony")
    add_deps("minirtc")
    on_build(function(target)
        local rtc = target:dep("minirtc")
        local function resolved(key)
            local result = {}
            for _, group in ipairs(rtc:get_from(key, "*")) do
                table.join2(result, group)
            end
            return table.unique(result)
        end

        os.mkdir("install/include")
        os.mkdir("install/lib")
        os.cp(rtc:targetfile(), "install/lib/")
        os.cp(path.join(source, "src/api/*.h"), "install/include/")
        local yuv = rtc:pkg("libyuv"):get("sysincludedirs")
        os.cp(path.join(yuv, "*"), "install/include/")

        -- Windows system libraries can be declared as either links or syslinks.
        local dirs = resolved("linkdirs")
        local links = resolved("links")
        table.join2(links, resolved("syslinks"))
        local exports = {}
        for _, link in ipairs(table.unique(links)) do
            local item = link:lower()
            for _, dir in ipairs(dirs) do
                local lib = path.join(dir, link .. ".lib")
                if os.isfile(lib) then
                    os.cp(lib, "install/lib/")
                    item = "lib/" .. link .. ".lib"
                    break
                end
            end
            table.insert(exports, item)
        end
        io.writefile("install/links.txt", table.concat(table.unique(exports), "\n"))
    end)
