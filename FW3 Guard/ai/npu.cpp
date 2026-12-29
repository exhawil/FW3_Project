#include <windows.h>
#include <ze_graph_ext.h>
#include "model.hpp"
#include <vector>
#include <string>
#include <stdexcept>
#include <cstring>
#include <memory>

namespace ai {
namespace {
// OpenVINO IR v11. Static shapes keep all layers on the NPU.
std::string ir() {
    std::string xml = R"(<net name="Guard" version="11"><layers>)", edges;
    int id = 0;
    auto port = [](int index, int rows, int cols) {
        return "<port id=\"" + std::to_string(index) + "\" precision=\"FP32\"><dim>" + std::to_string(rows) +
               "</dim><dim>" + std::to_string(cols) + "</dim></port>";
    };
    auto layer = [&](std::string name, std::string type, int rows, int cols, std::string data, int from, int width,
                     int other = -1, int otherRows = 1) {
        const auto n = std::to_string(id);
        xml += "<layer id=\"" + n + "\" name=\"" + name + "\" type=\"" + type + "\" version=\"opset1\">";
        if (!data.empty()) xml += "<data " + data + "/>";
        int count = 0;
        auto connect = [&](int source, int out, int r, int c) {
            edges += "<edge from-layer=\"" + std::to_string(source) + "\" from-port=\"" + std::to_string(out) +
                     "\" to-layer=\"" + n + "\" to-port=\"" + std::to_string(count) + "\"/>";
            xml += port(count++, r, c);
        };
        if (from >= 0) {
            xml += "<input>";
            connect(from, from == 0 ? 0 : (from == 5 || from == 10 ? 1 : 2), rows, width);
            if (other >= 0) connect(other, 0, otherRows, cols);
            xml += "</input>";
        }
        if (type != "Result") xml += "<output>" + port(count, rows, cols) + "</output>";
        xml += "</layer>";
        ++id;
    };
    auto constant = [&](int r, int c, size_t offset) {
        layer("w" + std::to_string(id), "Const", r, c,
              "element_type=\"f32\" shape=\"" + std::to_string(r) + "," + std::to_string(c) + "\" offset=\"" +
                  std::to_string(offset) + "\" size=\"" + std::to_string(4 * r * c) + "\"",
              -1, 0);
    };
    constexpr auto mat = R"(transpose_a="false" transpose_b="false")";
    layer("features", "Parameter", 16, 32, R"(element_type="f32" shape="16,32")", -1, 0);
    constant(32, 16, offsetof(Model, hidden));
    layer("dense", "MatMul", 16, 16, mat, 0, 32, 1, 32);
    constant(1, 16, offsetof(Model, bias));
    layer("biased", "Add", 16, 16, "", 2, 16, 3);
    layer("relu", "ReLU", 16, 16, "", 4, 16);
    constant(16, 1, offsetof(Model, output));
    layer("output", "MatMul", 16, 1, mat, 5, 16, 6, 16);
    constant(1, 1, offsetof(Model, offset));
    layer("logit", "Add", 16, 1, "", 7, 1, 8);
    layer("probability", "Sigmoid", 16, 1, "", 9, 1);
    layer("scores", "Result", 16, 1, "", 10, 1);
    return xml + "</layers><edges>" + edges + "</edges></net>";
}

void check(ze_result_t result, const char* api) {
    if (result != ZE_RESULT_SUCCESS)
        throw std::runtime_error(std::string(api) + ": " + std::to_string(unsigned(result)));
}
#define CALL(fn, ...) check(fn(__VA_ARGS__), #fn)
struct Engine {
    struct Module {
        HMODULE handle = LoadLibraryExW(L"ze_loader.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        ~Module() { if (handle) FreeLibrary(handle); }
    } lib;
    template <typename T> T load(const char* name) {
        auto address = lib.handle ? GetProcAddress(lib.handle, name) : nullptr;
        if (!address) throw std::runtime_error(name);
        return reinterpret_cast<T>(address);
    }
#define API(name) decltype(&::name) name = load<decltype(&::name)>(#name)
    API(zeInit);
    API(zeDriverGet);
    API(zeDeviceGet);
    API(zeDeviceGetProperties);
    API(zeDriverGetExtensionFunctionAddress);
    API(zeContextCreate);
    API(zeContextDestroy);
    API(zeCommandQueueCreate);
    API(zeCommandQueueDestroy);
    API(zeCommandQueueExecuteCommandLists);
    API(zeCommandQueueSynchronize);
    API(zeCommandListCreate);
    API(zeCommandListClose);
    API(zeCommandListDestroy);
    API(zeCommandListReset);
    API(zeMemAllocHost);
    API(zeMemFree);
#undef API
    ze_graph_dditable_ext_t* graphApi{};
    ze_context_handle_t context{};
    ze_graph_handle_t graph{};
    ze_command_queue_handle_t queue{};
    ze_command_list_handle_t list{};
    void *input{}, *output{};
    ~Engine() {
        if (list) zeCommandListDestroy(list);
        if (queue) zeCommandQueueDestroy(queue);
        if (graph) graphApi->pfnDestroy(graph);
        if (input) zeMemFree(context, input);
        if (output) zeMemFree(context, output);
        if (context) zeContextDestroy(context);
    }
    void run() {
        CALL(zeCommandQueueExecuteCommandLists, queue, 1, &list, nullptr);
        CALL(zeCommandQueueSynchronize, queue, 5000000000ULL);
    }
    void init(const Model& m) {
        CALL(zeInit, ZE_INIT_FLAG_VPU_ONLY);
        uint32_t count = 0;
        CALL(zeDriverGet, &count, nullptr);
        std::vector<ze_driver_handle_t> drivers(count);
        CALL(zeDriverGet, &count, drivers.data());
        ze_device_handle_t device{};
        ze_driver_handle_t driver{};
        for (auto d : drivers) {
            uint32_t n = 0;
            CALL(zeDeviceGet, d, &n, nullptr);
            std::vector<ze_device_handle_t> devices(n);
            CALL(zeDeviceGet, d, &n, devices.data());
            for (auto dev : devices) {
                ze_device_properties_t p{ZE_STRUCTURE_TYPE_DEVICE_PROPERTIES};
                CALL(zeDeviceGetProperties, dev, &p);
                if (p.vendorId == 0x8086 && p.type == ZE_DEVICE_TYPE_VPU) {
                    device = dev;
                    driver = d;
                    break;
                }
            }
            if (device) break;
        }
        if (!device) throw std::runtime_error("Intel NPU unavailable");
        CALL(zeDriverGetExtensionFunctionAddress, driver, ZE_GRAPH_EXT_NAME, reinterpret_cast<void**>(&graphApi));
        if (!graphApi) throw std::runtime_error("Graph API unavailable");
        ze_context_desc_t cd{ZE_STRUCTURE_TYPE_CONTEXT_DESC};
        CALL(zeContextCreate, driver, &cd, &context);
        ze_device_graph_properties_t props{ZE_STRUCTURE_TYPE_DEVICE_GRAPH_PROPERTIES};
        CALL(graphApi->pfnDeviceGetGraphProperties, device, &props);
        std::vector<uint8_t> blob;
        auto add = [&](const auto& v, size_t size) {
            const auto p = reinterpret_cast<const uint8_t*>(&v);
            blob.insert(blob.end(), p, p + size);
        };
        auto xml = ir();
        add(props.compilerVersion, sizeof(props.compilerVersion));
        add(uint32_t{2}, 4);
        add(uint64_t(xml.size()), 8);
        add(xml.front(), xml.size());
        add(uint64_t(sizeof(m)), 8);
        add(m, sizeof(m));
        ze_graph_desc_t desc{
            ZE_STRUCTURE_TYPE_GRAPH_DESC,
            nullptr,
            ZE_GRAPH_FORMAT_NGRAPH_LITE,
            blob.size(),
            blob.data(),
            R"(--inputs_precisions="features:FP32" --inputs_layouts="features:NC" --outputs_precisions="probability:FP32" --outputs_layouts="probability:NC")"};
        CALL(graphApi->pfnCreate, context, device, &desc, &graph);
        ze_command_queue_desc_t qd{ZE_STRUCTURE_TYPE_COMMAND_QUEUE_DESC};
        CALL(zeCommandQueueCreate, context, device, &qd, &queue);
        ze_command_list_desc_t ld{ZE_STRUCTURE_TYPE_COMMAND_LIST_DESC};
        CALL(zeCommandListCreate, context, device, &ld, &list);
        CALL(graphApi->pfnAppendGraphInitialize, list, graph, nullptr, 0, nullptr);
        CALL(zeCommandListClose, list);
        run();
        CALL(zeCommandListReset, list);
        ze_host_mem_alloc_desc_t hd{ZE_STRUCTURE_TYPE_HOST_MEM_ALLOC_DESC};
        CALL(zeMemAllocHost, context, &hd, sizeof(Batch), 64, &input);
        CALL(zeMemAllocHost, context, &hd, sizeof(Scores), 64, &output);
        for (unsigned i = 0; i < 2; ++i) {
            ze_graph_argument_properties_t arg{ZE_STRUCTURE_TYPE_GRAPH_ARGUMENT_PROPERTIES};
            CALL(graphApi->pfnGetArgumentProperties, graph, i, &arg);
            const bool in = arg.type == ZE_GRAPH_ARGUMENT_TYPE_INPUT;
            if (arg.networkPrecision != ZE_GRAPH_ARGUMENT_PRECISION_FP32 || arg.dims[0] != 16 ||
                arg.dims[1] != (in ? 32u : 1u))
                throw std::runtime_error("Incompatible tensor");
            CALL(graphApi->pfnSetArgumentValue, graph, i, in ? input : output);
        }
        CALL(graphApi->pfnAppendGraphExecute, list, graph, nullptr, nullptr, 0, nullptr);
        CALL(zeCommandListClose, list);
    }
};
std::unique_ptr<Engine> instance;
bool cpuOnly = false;
Scores infer_npu(const Model& model, const Batch& batch) {
    if (!instance) {
        auto next = std::make_unique<Engine>();
        next->init(model);
        instance = std::move(next);
    }
    auto& engine = *instance;
    std::memcpy(engine.input, &batch, sizeof(batch));
    engine.run();
    Scores scores;
    std::memcpy(&scores, engine.output, sizeof(scores));
    return scores;
}
} // namespace
void release_npu() { instance.reset(); }
bool using_cpu() { return cpuOnly; }

Scores infer(const Model& model, const Batch& batch, unsigned count) {
    if (count > batch.size()) throw std::invalid_argument("Invalid batch size");
    if (!cpuOnly) {
        try {
            const bool first = !instance;
            auto scores = infer_npu(model, batch);
            for (unsigned i = 0; i < count; ++i) {
                Scores hidden{};
                if (!std::isfinite(scores[i]) || scores[i] < 0 || scores[i] > 1 ||
                    (first && std::abs(scores[i] - predict(model, batch[i], hidden)) >= .015f))
                    throw std::runtime_error("Invalid NPU output");
            }
            return scores;
        } catch (const std::runtime_error&) {
            // Do not retry discovery on every batch, model change or idle wake.
            release_npu();
            cpuOnly = true;
        }
    }
    Scores scores{}, hidden{};
    for (unsigned i = 0; i < count; ++i)
        scores[i] = predict(model, batch[i], hidden);
    return scores;
}
} // namespace ai
