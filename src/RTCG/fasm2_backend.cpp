#include "fasm_backend.h"
#include "fasm2_elements.h"
#include "fasm2_runtime_abi.h"

#include <algorithm>
#include <array>
#include <codecvt>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
using std::string;
using Text = std::ostringstream;

struct Node {
    id_element element;
    string type;
    int number;
    int parentPanel;
};

struct Widget {
    const char *windowClass;
    const char *style;
    const char *caption;
    const char *event;
    const char *notification;
};

struct Argument {
    string value = "0";
    string kind = "0";
    string length = "0";
};

const Argument incoming{"[value]", "[kind]", "[length]"};

const std::map<string, Widget> widgets{
    {"Button", {"BUTTON", "BS_PUSHBUTTON or WS_TABSTOP", "Caption", "onClick", "BN_CLICKED"}},
    {"Label", {"STATIC", "SS_LEFT", "Caption", nullptr, nullptr}},
    {"Edit", {"EDIT", "WS_BORDER or ES_AUTOHSCROLL or WS_TABSTOP", "Text", "onChange", "EN_CHANGE"}},
    {"Memo", {"EDIT", "WS_BORDER or ES_MULTILINE or ES_AUTOVSCROLL or WS_VSCROLL", "Text", "onChange", "EN_CHANGE"}},
    {"ComboBox", {"COMBOBOX", "WS_VSCROLL or WS_TABSTOP", "Text", "onChange", "CBN_EDITCHANGE"}},
    {"CheckBox", {"BUTTON", "BS_AUTOCHECKBOX or WS_TABSTOP", "Caption", "onCheck", "BN_CLICKED"}},
    {"RadioButton", {"BUTTON", "BS_AUTORADIOBUTTON or WS_TABSTOP", "Caption", "onSelect", "BN_CLICKED"}},
    {"GroupBox", {"BUTTON", "BS_GROUPBOX", "Caption", nullptr, nullptr}},
    {"Panel", {"STATIC", "SS_LEFT or WS_BORDER or SS_NOTIFY", "Caption", "onClick", "STN_CLICKED"}},
};

class Generator {
public:
    explicit Generator(TCodeGenTools &tools) : api(tools) {}

    string run(id_sdk sdk) {
        collect(sdk);
        if (!form) throw std::runtime_error("FASM2 Win64 requires MainForm");
        for (const auto &node : nodes)
            for (int i = 0; i < api.elGetPtCount(node.element); ++i) {
                const auto point = api.elGetPt(node.element, i);
                const auto link = api.ptGetRLinkPoint(point);
                if (link && api.ptGetType(point) == pt_Event) {
                    if (!supportedEvent(node, api.ptGetName(point)))
                        throw std::runtime_error("Unsupported FASM2 Win64 event: " + node.type + '.' + api.ptGetName(point));
                    events.emplace(point, "event_" + std::to_string(events.size() + 1));
                }
            }

        Text init, commands, timers, handlers, catalogs, caption, styles, layout;
        themeStyle(styles, "theme_form", form, "THEME_FORM");
        const auto formFont = fontSpec(form, true);
        for (const auto &node : nodes)
            if (node.type == "TranslationCatalog" && propInt(node.element, "AutoLoad") == 0) {
                translations = true;
                const auto path = propText(node.element, "NameDir");
                auto file = literal(path);
                if (!path.empty() && propInt(node.element, "__relative_NameDir")) {
                    catalogs << " invoke " << runtime("FasmResolveSchemePath") << ',' << file
                             << "\n mov [initial_text],rax\n";
                    file = "[initial_text]";
                }
                catalogs << " invoke " << runtime("FasmLoad") << ',' << file << ",0,0\n";
                freeInitial(catalogs, file);
            }
        for (const auto &node : nodes) {
            if (const auto widget = widgets.find(node.type); widget != widgets.end()) {
                themeStyle(styles, "theme_control_" + std::to_string(node.number), node.element, themeRole(node.type));
                createControl(node, widget->second, init, commands, layout);
            }
            else if (node.type == "Timer")
                createTimer(node, init, timers);
            else if (node.type == "SerialPort")
                createSerial(node, init);
        }
        for (const auto &node : nodes)
            for (int i = 0; i < api.elGetPtCount(node.element); ++i) {
                const auto point = api.elGetPt(node.element, i);
                const auto handler = events.find(point);
                if (handler == events.end()) continue;
                Text body;
                temporaries.clear();
                if (node.type == "Button" && string(api.ptGetName(point)) == "onClick") {
                    const auto arg = input(body, node.element, "Data", dataProperty(node.element));
                    body << " mov rax," << arg.value << "\n mov [value],rax\n"
                         << " mov rax," << arg.kind << "\n mov [kind],rax\n"
                         << " mov rax," << arg.length << "\n mov [length],rax\n";
                }
                work(body, api.ptGetRLinkPoint(point));
                handlers << "proc " << handler->second << " value,kind,length\n";
                for (size_t temp = 0; temp < temporaries.size(); ++temp)
                    handlers << " local tmp_" << temp << ":QWORD\n";
                handlers << " mov [value],rcx\n mov edx,edx\n mov [kind],rdx\n mov [length],r8\n" << body.str();
                for (size_t temp = temporaries.size(); temp-- > 0;)
                    if (temporaries[temp]) handlers << " invoke LocalFree,[tmp_" << temp << "]\n";
                handlers << " ret\nendp\n";
            }

        const auto title = initialText(caption, form, "Caption");
        const auto border = std::clamp(propInt(form, "BorderStyle"), 0, 7);
        static constexpr std::array formStyles{
            "WS_POPUP",
            "WS_CAPTION or WS_SYSMENU or WS_MINIMIZEBOX",
            "WS_OVERLAPPEDWINDOW",
            "WS_CAPTION or WS_SYSMENU",
            "WS_CAPTION or WS_SYSMENU",
            "WS_CAPTION or WS_SYSMENU or WS_THICKFRAME",
            "WS_POPUP",
            "WS_POPUP or WS_THICKFRAME"
        };
        const char *extendedStyle = border == 4 || border == 5 ? "WS_EX_TOOLWINDOW" :
                                    border == 6 ? "WS_EX_DLGMODALFRAME" : "0";
        const auto width = std::max(1, propInt(form, "Width"));
        const auto height = std::max(1, propInt(form, "Height"));
        Text out;
        out << "include 'fasm2.inc'\nformat PE64 GUI 6.0\nentry start\ninclude 'win64w.inc'\n"
            << "include 'hiasm_theme.inc'\ntheme_mode = " << std::clamp(propInt(form, "Theme"), 0, 2) << '\n'
            << "include 'hiasm_layout.inc'\ninclude 'hiasm_text.inc'\n"
            << "hiasm_form_has_font = " << (propInt(form, "__fontPoints") > 0) << '\n'
            << "hiasm_form_style = WS_CLIPCHILDREN or " << formStyles[border] << '\n'
            << "section '.data' data readable writeable\n"
            << "hinstance dq 0\nh_main dq 0\ninitial_text dq 0\ninitial_items dq 0\nready db 0\nalign 8\n"
            << "message MSG\nwindow_class WNDCLASS\nclass_name du 'HiAsmForm',0\n"
            << "hiasm_theme_data\nalign 8\ntheme_styles:\n" << styles.str() << "theme_styles_end:\n"
            << "hiasm_layout_data\nhiasm_text_data\nalign 8\nhiasm_form_spec HiasmFont " << formFont
            << "\nhiasm_fallback_font HiasmFont hiasm_default_font,9,0,1,0\n"
            << "hiasm_controls:\n" << layout.str() << "hiasm_controls_end:\n"
            << data.str()
            << "section '.code' code readable executable\n"
            << "proc start\n fastcall hiasm_enable_dpi\n invoke GetModuleHandleW,0\n mov [hinstance],rax\n"
            << " mov [window_class.hInstance],rax\n mov [window_class.lpfnWndProc],window_proc\n"
            << " mov [window_class.lpszClassName],class_name\n mov [window_class.hbrBackground],COLOR_BTNFACE+1\n"
            << " invoke LoadCursorW,0,IDC_ARROW\n mov [window_class.hCursor],rax\n";
        if (!imports.empty()) out << " invoke FasmInit\n" << catalogs.str();
        if (propInt(form, "Icon") > 0)
            out << " invoke LoadIconW,[hinstance]," << propInt(form, "Icon") << "\n mov [window_class.hIcon],rax\n";
        out
            << " invoke RegisterClassW,addr window_class\n test eax,eax\n jz .error\n" << caption.str()
            << " invoke CreateWindowExW," << extendedStyle << ",class_name," << title << ",hiasm_form_style,"
            << propInt(form, "Left") << ',' << propInt(form, "Top") << ','
            << width << ',' << height
            << ",0,0,[hinstance],0\n test rax,rax\n jz .error\n mov [h_main],rax\n";
        freeInitial(out, title);
        out << " fastcall hiasm_fit_form,[h_main],hiasm_form_style," << extendedStyle << ',' << width << ',' << height
            << "\n fastcall hiasm_theme_update,[h_main]\n" << init.str()
            << " fastcall hiasm_layout_controls\n mov [ready],1\n";
        if (propInt(form, "Visible") == 0) out << " invoke ShowWindow,[h_main],SW_SHOW\n";
        call(out, form, "onCreate", "0");
        if (serial) out << " cmp [ready],0\n je .exit\n invoke SetTimer,[h_main],65536,15,0\n";
        out << ".loop:\n invoke GetMessageW,addr message,0,0,0\n test eax,eax\n js .error\n jz .exit\n"
            << " invoke TranslateMessage,addr message\n invoke DispatchMessageW,addr message\n";
        if (serial) out << " cmp [ready],0\n je .exit\n invoke FasmProcessEvents\n cmp [ready],0\n je .exit\n";
        out << " jmp .loop\n"
            << ".exit:\n invoke ExitProcess,0\n.error:\n invoke ExitProcess,1\nendp\n"
            << "proc window_proc hwnd,wmsg,wparam,lparam\n"
            << " mov [hwnd],rcx\n mov [wmsg],rdx\n mov [wparam],r8\n mov [lparam],r9\n"
            << " cmp edx,WM_ERASEBKGND\n jne .system_colors\n"
            << " fastcall hiasm_theme_erase,[hwnd],[wparam]\n test rax,rax\n jz .default\n ret\n"
            << ".system_colors:\n cmp edx,WM_WININICHANGE\n je .refresh\n cmp edx,WM_SYSCOLORCHANGE\n jne .control_colors\n"
            << ".refresh:\n fastcall hiasm_theme_update,[hwnd]\n"
            << " cmp [ready],0\n je .redraw\n cmp dword [wmsg],WM_WININICHANGE\n jne .redraw\n"
            << " fastcall hiasm_layout_controls\n.redraw:\n"
            << " invoke RedrawWindow,[hwnd],0,0,RDW_INVALIDATE or RDW_ERASE or RDW_ALLCHILDREN or RDW_FRAME\n jmp .default\n"
            << ".control_colors:\n cmp edx,WM_CTLCOLOREDIT\n jb .destroy\n cmp edx,WM_CTLCOLORSTATIC\n ja .destroy\n"
            << " fastcall hiasm_theme_control_color,[wparam],[lparam]\n test rax,rax\n jz .default\n ret\n"
            << ".destroy:\n"
            << " cmp dword [wmsg],WM_DESTROY\n jne .command\n mov [ready],0\n invoke PostQuitMessage,0\n xor eax,eax\n ret\n"
            << ".command:\n cmp [ready],0\n je .default\n"
            << " cmp edx,HIASM_WM_DPICHANGED\n jne .dispatch\n"
            << " fastcall hiasm_resize_dpi,[hwnd],dword [wparam],[lparam]\n xor eax,eax\n ret\n.dispatch:\n";
        if (!timers.str().empty())
            out << " cmp dword [wmsg],WM_TIMER\n jne .controls\n" << timers.str() << ".controls:\n";
        out << " cmp dword [wmsg],WM_COMMAND\n jne .default\n"
            << commands.str()
            << ".default:\n invoke DefWindowProcW,[hwnd],[wmsg],[wparam],[lparam]\n ret\nendp\n"
            << handlers.str() << "hiasm_theme_code\nhiasm_layout_code\nhiasm_text_code\n"
            << "section '.idata' import data readable writeable\n"
            << "library kernel32,'KERNEL32.DLL',user32,'USER32.DLL',gdi32,'GDI32.DLL',advapi32,'ADVAPI32.DLL',"
            << "dwmapi,'DWMAPI.DLL',comctl32,'COMCTL32.DLL'";
        if (!imports.empty()) out << ",hiasm_runtime,'hiasm-fasm2-runtime.dll'";
        out << "\ninclude 'api/kernel32.inc'\ninclude 'api/user32.inc'\nhiasm_theme_imports\n";
        if (!imports.empty()) {
            out << "import hiasm_runtime,FasmInit,'FasmInit'";
            if (serial) out << ",FasmProcessEvents,'FasmProcessEvents'";
            for (const auto &name : imports) out << ',' << name << ",'" << name << "'";
            out << '\n';
        }
        return out.str();
    }

private:
    TCodeGenTools &api;
    std::vector<Node> nodes;
    std::map<id_point, string> events;
    std::map<string, string> literals;
    std::map<id_element, id_element> frames, frameOwners;
    std::set<string> imports;
    bool translations = false, serial = false;
    std::vector<bool> temporaries;
    std::set<id_point> resolvingData;
    id_element form = nullptr;
    Text data;

    void collect(id_sdk sdk, id_element owner = nullptr, int parentPanel = 0) {
        const std::string_view ownerType = owner ? api.elGetClassName(owner) : "";
        for (int i = 0; i < api.sdkGetCount(sdk); ++i) {
            const auto element = api.sdkGetElement(sdk, i);
            if (api.elGetFlag(element) & ELEMENT_FLG_IS_SYSTEM) continue;
            const string type = api.elGetClassName(element);
            const bool frame = (type == "PlatformFlagFrame" && fasm2PlatformContainer(ownerType)) ||
                               (type == "EditMulti" && ownerType == "Panel");
            if (frame && !frames.count(owner)) {
                frames.emplace(owner, element);
                frameOwners.emplace(element, owner);
            } else if (!supportsFasm2Element(type)) {
                throw std::runtime_error("Element is not available in FASM2 Win64: " + type);
            }
            if (type == "MainForm") {
                if (owner || form) throw std::runtime_error("FASM2 Win64 requires one root MainForm");
                form = element;
            }
            const int number = int(nodes.size() + 1);
            nodes.push_back({element, type, number, parentPanel});
            if (const auto child = api.elGetSDK(element)) {
                if (type == "Panel") {
                    collect(child, element, number);
                    if (!frames.count(element))
                        throw std::runtime_error("FASM2 Panel requires EditMulti");
                } else if (!fasm2PlatformContainer(type)) {
                    throw std::runtime_error("Unsupported FASM2 Win64 container: " + type);
                } else if (type == "Win32FlagContainer") {
                    collect(child, element, parentPanel);
                    if (!frames.count(element))
                        throw std::runtime_error("FASM2 platform container requires PlatformFlagFrame");
                }
            }
        }
    }

    string runtime(const string &name) {
        imports.insert(name);
        return name;
    }

    id_prop property(id_element element, const string &name) {
        for (int i = 0; i < api.elGetPropCount(element); ++i) {
            const auto p = api.elGetProperty(element, i);
            if (name == api.propGetName(p)) return p;
        }
        return nullptr;
    }

    int propInt(id_element element, const string &name) {
        const auto p = property(element, name);
        return p ? api.propToInteger(p) : 0;
    }

    string propText(id_element element, const string &name) {
        const auto p = property(element, name);
        return p ? api.propToString(p) : "";
    }

    string literal(const string &value) {
        const auto [item, inserted] = literals.emplace(value, "text_" + std::to_string(literals.size()));
        if (inserted) {
            const auto units = std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t>{}.from_bytes(value);
            data << item->second << " dw ";
            for (const auto unit : units) data << static_cast<unsigned int>(unit) << ',';
            data << "0\n";
        }
        return item->second;
    }

    bool supportedEvent(const Node &node, const string &name) {
        if (node.type == "MainForm") return name == "onCreate";
        if (node.type == "Edit" && name == "onEnter") return true;
        if (node.type == "Hub") return name.compare(0, 7, "onEvent") == 0;
        if (node.type == "DoData") return name == "onEventData";
        if (node.type == "Timer") return name == "onTimer" || name == "onStop";
        if (fasm2PlatformFlag(node.type)) return name == "onTrue" || name == "onFalse";
        if (fasm2PlatformContainer(node.type)) return name.compare(0, 7, "onEvent") == 0;
        if (node.type == "PlatformFlagFrame" || node.type == "EditMulti") return name.compare(0, 6, "doWork") == 0;
        if (node.type == "Panel" && name.compare(0, 7, "onEvent") == 0) return true;
        if (node.type == "PlatformInfo")
            return name == "onWindows" || name == "onLinux" || name == "onMacOS" || name == "onOther";
        if (node.type == "TranslateText") return name == "onText";
        if (node.type == "TranslationCatalog") return name == "onLoaded" || name == "onCleared" || name == "onError";
        if (node.type == "TsExport") return name == "onExport" || name == "onError";
        if (node.type == "TsImport") return name == "onImport" || name == "onError";
        if (node.type == "ODialog" || node.type == "SDialog") return name == "onExecute" || name == "onCancel";
        if (node.type == "SerialPort") return name.compare(0, 2, "on") == 0;
        if (node.type == "Write") return false;
        const auto &widget = widgets.at(node.type);
        return widget.event && name == widget.event;
    }

    const string *event(id_element element, const string &name) {
        for (int i = 0; i < api.elGetPtCount(element); ++i) {
            const auto point = api.elGetPt(element, i);
            if (name != api.ptGetName(point)) continue;
            const auto found = events.find(point);
            return found == events.end() ? nullptr : &found->second;
        }
        return nullptr;
    }

    void call(Text &out, id_element element, const string &name, const string &argument,
              const string &kind = "0", const string &size = "0") {
        if (const auto handler = event(element, name))
            out << " fastcall " << *handler << ',' << argument << ',' << kind << ',' << size << '\n';
    }

    string callback(id_element element, const string &name) {
        if (const auto handler = event(element, name)) return *handler;
        return "0";
    }

    void forward(Text &out, id_element element, const string &name, const Argument &argument = incoming) {
        call(out, element, name, argument.value, argument.kind, argument.length);
    }

    string slot(bool owned = false) {
        auto name = "[tmp_" + std::to_string(temporaries.size()) + "]";
        temporaries.push_back(owned);
        return name;
    }

    Argument textValue(const string &value) { return {literal(value), std::to_string(Fasm2::Text)}; }
    static Argument integerValue(int value) { return {std::to_string(value), std::to_string(Fasm2::Integer)}; }

    Argument dataProperty(id_element element) {
        const auto value = property(element, "Data");
        if (!value || api.dtType(value) == data_null) return incoming;
        if (api.dtType(value) == data_str || api.dtType(value) == data_real) return textValue(api.dtStr(value));
        if (api.dtType(value) == data_int) return integerValue(api.dtInt(value));
        throw std::runtime_error("Unsupported FASM2 Data property type");
    }

    string widgetText(Text &out, const Argument &arg) {
        if (arg.kind == std::to_string(Fasm2::Text)) return arg.value;
        if (arg.kind == std::to_string(Fasm2::Empty)) return literal("");
        const auto owned = slot(true);
        const auto text = slot();
        out << " fastcall hiasm_payload_text," << arg.value << ',' << arg.kind << ",addr "
            << owned.substr(1, owned.size() - 2) << "\n mov " << text << ",rax\n";
        return text;
    }

    string coerce(Text &out, const Argument &argument, Fasm2::ValueKind kind, const string &fallback) {
        const auto expected = std::to_string(kind);
        if (argument.kind == expected) return argument.value;
        if (argument.kind != incoming.kind) return fallback;
        const auto temp = slot();
        out << " mov rax," << fallback << "\n cmp dword [kind]," << expected
            << "\n cmove rax,[value]\n mov " << temp << ",rax\n";
        return temp;
    }

    string returned(Text &out, const string &name, const string &parameters = {}, bool owned = true) {
        const auto temp = slot(owned);
        out << " invoke " << runtime(name) << parameters << "\n mov " << temp << ",rax\n";
        return temp;
    }

    const Node &findNode(id_element element) const {
        const auto node = std::find_if(nodes.begin(), nodes.end(), [element](const auto &n) { return n.element == element; });
        if (node == nodes.end()) throw std::runtime_error("Missing FASM2 Win64 link endpoint");
        return *node;
    }

    id_point dataLink(id_element element, const string &name) {
        for (int i = 0; i < api.elGetPtCount(element); ++i) {
            const auto point = api.elGetPt(element, i);
            if (api.ptGetType(point) != pt_Data || name != api.ptGetName(point)) continue;
            return api.ptGetRLinkPoint(point);
        }
        return nullptr;
    }

    Argument input(Text &out, id_element element, const string &name, const Argument &fallback) {
        if (const auto link = dataLink(element, name)) {
            if (!resolvingData.insert(link).second)
                throw std::runtime_error("Cyclic FASM2 data points");
            auto result = variable(out, findNode(api.ptGetParent(link)), api.ptGetName(link));
            resolvingData.erase(link);
            return result;
        }
        return fallback;
    }

    string inputText(Text &out, id_element element, const string &name, const string &fallback, bool payload = false) {
        const auto text = textValue(fallback);
        const auto arg = input(out, element, name, payload ? incoming : text);
        return coerce(out, arg, Fasm2::Text, text.value);
    }

    string translation(Text &out, id_element element, bool payload) {
        const auto source = inputText(out, element, "Text", propText(element, "Source"), payload);
        const auto context = inputText(out, element, "Context", propText(element, "Context"));
        const auto comment = inputText(out, element, "Disambiguation", propText(element, "Disambiguation"));
        const auto number = integerValue(propInt(element, "Number"));
        const auto count = coerce(out, input(out, element, "Number", number), Fasm2::Integer, number.value);
        return returned(out, "FasmTranslate", ',' + context + ',' + source + ',' + comment + ',' + count);
    }

    Argument variable(Text &out, const Node &node, const string &name) {
        const auto text = std::to_string(Fasm2::Text);
        if (node.type == "PlatformInfo") {
            if (name == "Name") return textValue("Windows");
            if (name == "Kernel") return textValue("winnt");
            if (name == "Architecture") return textValue("x86_64");
        } else if (fasm2PlatformFlag(node.type) && name == "Match") {
            return integerValue(node.type == "Win32Flag");
        } else if (((node.type == "Edit" || node.type == "Memo") && name == "Text") ||
                   (node.type == "ComboBox" && name == "EditText") ||
                   (name == "Caption" && (node.type == "MainForm" || widgets.count(node.type)))) {
            const auto buffer = slot(true);
            const auto window = node.type == "MainForm" ? string("h_main") : handle(node);
            out << " fastcall hiasm_window_text,[" << window << "]\n mov " << buffer << ",rax\n";
            return {buffer, text};
        } else if (node.type == "Panel" && name.compare(0, 3, "Var") == 0) {
            if (const auto frame = frames.find(node.element); frame != frames.end())
                return input(out, frame->second, name, {});
        } else if (node.type == "EditMulti" && name.compare(0, 4, "Data") == 0) {
            return input(out, frameOwners.at(node.element), name, {});
        } else if (node.type == "TranslateText" && name == "Translation") {
            return {translation(out, node.element, false), text};
        } else if (node.type == "TranslationCatalog") {
            if (name == "Language") return {returned(out, "FasmLanguage"), text};
            if (name == "SystemLocale") return {returned(out, "FasmLocale"), text};
        } else if (node.type == "SerialPort" && name == "Connected") {
            return {returned(out, "FasmSerialConnected", ",[" + handle(node) + ']', false),
                    std::to_string(Fasm2::Integer)};
        }
        throw std::runtime_error("Unsupported FASM2 Win64 data output: " + node.type + '.' + name);
    }

    string initialText(Text &out, id_element element, const char *name, const string &destination = "[initial_text]") {
        const auto text = propText(element, name);
        const auto original = literal(text);
        if (!translations || text.empty() || !propInt(element, string("__translate_") + name)) return original;
        const auto prop = property(element, name);
        const bool multiline = prop && api.propGetType(prop) == data_list;
        out << " invoke " << runtime("FasmTranslateUi") << ',' << original << ',' << multiline
            << "\n mov " << destination << ",rax\n";
        return destination;
    }

    static void freeInitial(Text &out, const string &text) {
        if (text == "[initial_text]" || text == "[initial_items]") out << " invoke LocalFree," << text << '\n';
    }

    static string handle(const Node &node) { return "h_control_" + std::to_string(node.number); }

    static const char *themeRole(const string &type) {
        if (type == "Edit" || type == "Memo") return "THEME_INPUT";
        if (type == "Button") return "THEME_PUSH";
        if (type == "CheckBox") return "THEME_CHECK";
        if (type == "RadioButton") return "THEME_RADIO";
        if (type == "GroupBox") return "THEME_GROUP";
        if (type == "ComboBox") return "THEME_COMBO";
        return "THEME_SURFACE";
    }

    void themeStyle(Text &out, const string &name, id_element element, const char *role) {
        const auto color = [&](const char *name) {
            const auto prop = property(element, name);
            return prop ? std::to_string(api.propToInteger(prop)) : string("THEME_INHERIT");
        };
        out << name << " HiasmThemeStyle " << color("Color") << ',' << color("Color.Dark") << ','
            << role << ",0,0,0,0\n";
    }

    string fontSpec(id_element element, bool root = false) {
        const auto family = propText(element, "__fontFamily");
        const int size = propInt(element, "__fontPoints");
        if (family.empty() || size < 1 || size > 256 || (!root && property(element, "ParentFont") &&
                                                       propInt(element, "ParentFont") == 0))
            return "0,0,0,1,0";
        return literal(family) + ',' + std::to_string(size) + ',' + std::to_string(propInt(element, "__fontStyle")) +
               ',' + std::to_string(std::clamp(propInt(element, "__fontCharset"), 0, 255)) + ",0";
    }

    void createControl(const Node &node, const Widget &widget, Text &init, Text &commands, Text &layout) {
        const auto id = std::to_string(node.number);
        const auto row = "control_" + id;
        const auto window = handle(node);
        const auto className = literal(widget.windowClass);
        const auto caption = initialText(init, node.element, widget.caption);
        const bool panel = node.type == "Panel" && frames.count(node.element);
        const auto parent = node.parentPanel ? "h_control_" + std::to_string(node.parentPanel) : "h_main";
        init << " invoke CreateWindowExW," << (panel ? "WS_EX_CONTROLPARENT" : "0") << ',' << className << ',' << caption
             << ",WS_CHILD or " << widget.style;
        if (panel) init << " or WS_CLIPCHILDREN";
        if (propInt(node.element, "Visible") == 0) init << " or WS_VISIBLE";
        if (propInt(node.element, "Enabled") != 0) init << " or WS_DISABLED";
        if (node.type == "Memo" && propInt(node.element, "ReadOnly") == 0) init << " or ES_READONLY";
        const auto align = std::clamp(propInt(node.element, "Alignment"), 0, 2);
        if (node.type == "Label" || node.type == "Panel") {
            static constexpr std::array alignment{"SS_LEFT", "SS_RIGHT", "SS_CENTER"};
            init << " or SS_CENTERIMAGE or " << alignment[align];
        } else if (node.type == "Edit" || node.type == "Memo") {
            static constexpr std::array alignment{"ES_LEFT", "ES_RIGHT", "ES_CENTER"};
            init << " or " << alignment[align];
        }
        const auto comboStyle = node.type == "ComboBox" ? propInt(node.element, "Style") : 0;
        if (node.type == "ComboBox") {
            static constexpr std::array styles{"CBS_SIMPLE", "CBS_DROPDOWN", "CBS_DROPDOWNLIST"};
            init << " or " << styles[std::clamp(comboStyle, 0, 2)];
        }
        layout << row << " HiasmControl 0,0," << propInt(node.element, "Left") << ',' << propInt(node.element, "Top") << ','
               << std::max(1, propInt(node.element, "Width")) << ',' << std::max(1, propInt(node.element, "Height")) << ','
               << (comboStyle != 0) << ",0," << fontSpec(node.element) << "\n"
               << "label " << window << ":qword at " << row << ".window\n";
        init << ",0,0,1,1,[" << parent << "]," << id << ",[hinstance],0\n test rax,rax\n jz .error\n mov [" << window << "],rax\n";
        init << " fastcall hiasm_theme_attach,[" << window << "],theme_control_" << id << '\n';
        if (panel)
            init << " invoke SetWindowSubclass,[" << window << "],hiasm_panel_notifications,1,[h_main]\n";
        if (node.type == "Edit")
            if (const auto handler = event(node.element, "onEnter"))
                init << " invoke SetWindowSubclass,[" << window << "],hiasm_edit_enter,1," << *handler << '\n';
        if (node.type == "ComboBox") {
            if (!propText(node.element, "Strings").empty()) {
                const auto items = initialText(init, node.element, "Strings", "[initial_items]");
                init << " invoke " << runtime("FasmComboItems") << ",[" << window << "]," << items << '\n';
                freeInitial(init, items);
            }
            init << " fastcall hiasm_combo_text,[" << window << "]," << caption << ",0\n";
        }
        freeInitial(init, caption);
        if ((node.type == "CheckBox" && propInt(node.element, "Checked") == 0) ||
            (node.type == "RadioButton" && propInt(node.element, "Selected") == 0))
            init << " invoke SendMessageW,[" << window << "],BM_SETCHECK,BST_CHECKED,0\n";
        if (!widget.event) return;
        if (const auto handler = event(node.element, widget.event)) {
            commands << " cmp word [wparam]," << id << "\n jne .next_" << id
                     << "\n cmp word [wparam+2]," << widget.notification << "\n jne .next_" << id << '\n';
            if (string(widget.event) == "onChange")
                commands << " fastcall hiasm_emit_text,[" << window << "]," << *handler;
            else
                commands << " fastcall " << *handler << ",0,0,0";
            commands << "\n xor eax,eax\n ret\n.next_" << id << ":\n";
        }
    }

    static string timerCount(const Node &node) { return "timer_count_" + std::to_string(node.number); }

    void startTimer(Text &out, const Node &node) {
        const auto limit = propInt(node.element, "AutoStop");
        out << " mov [" << timerCount(node) << "]," << (limit > 0 ? limit : -1)
            << "\n invoke SetTimer,[h_main]," << node.number << ','
            << std::max(1, propInt(node.element, "Interval")) << ",0\n";
    }

    void createTimer(const Node &node, Text &init, Text &timers) {
        const auto id = std::to_string(node.number);
        const auto count = timerCount(node);
        data << "align 4\n" << count << " dd 0\n";
        if (propInt(node.element, "Enable") == 0) startTimer(init, node);
        timers << " cmp qword [wparam]," << id << "\n jne .timer_next_" << id
               << "\n cmp [" << count << "],0\n je .timer_handled_" << id << '\n';
        if (propInt(node.element, "AutoStop") > 0) {
            timers << " dec [" << count
                   << "]\n jnz .timer_tick_" << id << "\n invoke KillTimer,[h_main]," << id << '\n';
            call(timers, node.element, "onTimer", "0");
            call(timers, node.element, "onStop", "0");
            timers << " jmp .timer_handled_" << id << "\n.timer_tick_" << id << ":\n";
        }
        call(timers, node.element, "onTimer", "0");
        timers << ".timer_handled_" << id << ":\n xor eax,eax\n ret\n.timer_next_" << id << ":\n";
    }

    void createSerial(const Node &node, Text &init) {
        serial = true;
        const auto element = node.element;
        const auto port = handle(node);
        const auto config = "serial_events_" + std::to_string(node.number);
        data << "align 8\n" << port << " dq 0\n" << config << " dq ";
        data << callback(element, "onPorts") << ',' << callback(element, "onOpen") << ','
             << callback(element, "onClose") << ',' << callback(element, "onRead") << ','
             << callback(element, "onText") << ',' << callback(element, "onWrite") << ','
             << callback(element, "onError") << '\n';
        init << " invoke " << runtime("FasmSerialCreate") << ',' << config;
        for (const auto *name : {"BaudRate", "DataBits", "Parity", "StopBits", "LineEnding"})
            init << ',' << propInt(element, name);
        init << "\n mov [" << port << "],rax\n";
    }

    bool serialWork(Text &out, const Node &node, const string &name) {
        static const std::map<string, Fasm2::SerialCommand> actions{
            {"doEnumPorts", Fasm2::Enumerate}, {"doOpen", Fasm2::Open},
            {"doClose", Fasm2::Close}, {"doToggle", Fasm2::Toggle},
            {"doWrite", Fasm2::SendBytes}, {"doSendText", Fasm2::SendText},
        };
        const auto action = actions.find(name);
        if (action == actions.end()) return false;
        Argument arg;
        if (action->second == Fasm2::Open || action->second == Fasm2::Toggle)
            arg = {inputText(out, node.element, "Port", propText(node.element, "PortName"), true), "2"};
        else if (action->second == Fasm2::SendText)
            arg = {inputText(out, node.element, "Text", {}, true), "2"};
        else if (action->second == Fasm2::SendBytes)
            arg = incoming;
        out << " invoke " << runtime("FasmSerialCommand") << ",[" << handle(node) << "],"
            << action->second << ',' << arg.value << ',' << arg.kind << ',' << arg.length << '\n';
        return true;
    }

    string localizationPath(Text &out, id_element element, const string &propertyName, const string &inputName,
                            bool preferInput = false) {
        const auto path = propText(element, propertyName);
        auto fallback = textValue(path);
        if (!path.empty() && propInt(element, "__relative_" + propertyName))
            fallback.value = returned(out, "FasmResolveSchemePath", ',' + fallback.value);
        const auto connection = input(out, element, inputName, fallback);
        const auto file = coerce(out, connection, Fasm2::Text, fallback.value);
        if (preferInput && dataLink(element, inputName)) return file;
        return returned(out, "FasmPathArgument", ',' + incoming.value + ',' + incoming.kind + ',' + file, false);
    }

    bool localizationWork(Text &out, const Node &node, const string &name) {
        const auto target = node.element;
        if (node.type == "TsExport" && name == "doExport") {
            const auto file = localizationPath(out, target, "FileName", "FileName", true);
            const auto language = inputText(out, target, "Language", propText(target, "Language"));
            const char *messages = nullptr;
            api.GetParam(PARAM_FASM_TS_MESSAGES, &messages);
            out << " invoke " << runtime("FasmExport") << ',' << file << ',' << language << ','
                << literal(propText(target, "SourceLanguage")) << ',' << literal(messages ? messages : "[]") << ','
                << callback(target, "onExport") << ',' << callback(target, "onError") << '\n';
        } else if (node.type == "TsImport" && name == "doImport") {
            const auto file = localizationPath(out, target, "FileName", "FileName");
            out << " invoke " << runtime("FasmImportTs") << ',' << file << ','
                << callback(target, "onImport") << ',' << callback(target, "onError") << '\n';
        } else if (node.type == "TranslationCatalog" && name == "doLoad") {
            const auto file = localizationPath(out, target, "NameDir", dataLink(target, "NameDir") ? "NameDir" : "FileName");
            out << " invoke " << runtime("FasmLoad") << ',' << file << ','
                << callback(target, "onLoaded") << ',' << callback(target, "onError") << '\n';
        } else if (node.type == "TranslationCatalog" && name == "doClear") {
            out << " invoke " << runtime("FasmClear") << '\n';
            call(out, target, "onCleared", "0");
        } else if (node.type == "TranslateText" && name == "doTranslate") {
            const auto value = translation(out, target, true);
            forward(out, target, "onText", {value, std::to_string(Fasm2::Text)});
        } else {
            return false;
        }
        return true;
    }

    void work(Text &out, id_point point) {
        if (!point) return;
        const auto target = api.ptGetParent(point);
        const auto &node = findNode(target);
        const string name = api.ptGetName(point);
        if (node.type == "MainForm" && name == "doClose") {
            out << " invoke SendMessageW,[h_main],WM_CLOSE,0,0\n";
        } else if (node.type == "MainForm" && (name == "doRestore" || name == "doMinimize")) {
            out << " invoke ShowWindow,[h_main]," << (name == "doRestore" ? "SW_RESTORE" : "SW_MINIMIZE") << '\n';
        } else if (node.type == "ComboBox" && name == "doText") {
            const auto value = widgetText(out, input(out, target, "Str", incoming));
            out << " invoke " << runtime("FasmComboItems") << ",[" << handle(node) << "]," << value << '\n';
        } else if (node.type == "ComboBox" && (name == "doEditText" || name == "doSelectString")) {
            const auto value = widgetText(out, input(out, target, "Str", incoming));
            out << " fastcall hiasm_combo_text,[" << handle(node) << "]," << value << ',' << (name == "doSelectString") << '\n';
        } else if ((node.type == "MainForm" || widgets.count(node.type)) &&
                   (name == "doCaption" || name == "doText" || name == "doText2")) {
            const auto window = node.type == "MainForm" ? "h_main" : handle(node);
            const char *port = node.type == "Label" ? "Text" : "Str";
            const auto value = widgetText(out, input(out, target, port, incoming));
            const auto changed = (node.type == "Edit" || node.type == "Memo") && name == "doText"
                ? callback(target, "onChange") : "0";
            out << " fastcall hiasm_set_text,[" << window << "]," << value << ',' << changed << '\n';
        } else if (node.type == "Memo" && name == "doAppend") {
            const auto value = widgetText(out, input(out, target, "Str", incoming));
            out << " invoke GetWindowTextLengthW,[" << handle(node) << "]\n"
                << " invoke SendMessageW,[" << handle(node) << "],EM_SETSEL,eax,eax\n"
                << " invoke SendMessageW,[" << handle(node) << "],EM_REPLACESEL,0," << value << '\n';
        } else if (node.type == "Timer" && name == "doTimer") {
            startTimer(out, node);
        } else if (node.type == "Timer" && name == "doStop") {
            out << " mov [" << timerCount(node) << "],0\n invoke KillTimer,[h_main]," << node.number << '\n';
            call(out, target, "onStop", "0");
        } else if (node.type == "Hub" && name.compare(0, 7, "doEvent") == 0) {
            for (int i = 0; i < api.elGetPtCount(target); ++i) {
                const auto output = api.elGetPt(target, i);
                if (api.ptGetType(output) == pt_Event) forward(out, target, api.ptGetName(output));
            }
        } else if (node.type == "DoData" && name == "doData") {
            forward(out, target, "onEventData", input(out, target, "Data", dataProperty(target)));
        } else if (node.type == "PlatformInfo" && name == "doDetect") {
            forward(out, target, "onWindows", textValue("Windows"));
        } else if (fasm2PlatformFlag(node.type) && name == "doCheck") {
            forward(out, target, node.type == "Win32Flag" ? "onTrue" : "onFalse");
        } else if ((fasm2PlatformContainer(node.type) || node.type == "Panel") && name.compare(0, 6, "doWork") == 0) {
            if (const auto frame = frames.find(target); frame != frames.end()) forward(out, frame->second, name);
        } else if ((node.type == "PlatformFlagFrame" || node.type == "EditMulti") && name.compare(0, 7, "onEvent") == 0) {
            forward(out, frameOwners.at(target), name);
        } else if (node.type == "Write" && name == "doWrite") {
            const auto arg = input(out, target, "Data", incoming);
            out << " invoke " << runtime("FasmWrite") << ',' << arg.value << ',' << arg.kind << ',' << arg.length << '\n';
        } else if ((node.type == "ODialog" || node.type == "SDialog") && name.compare(0, 9, "doExecute") == 0) {
            const auto file = inputText(out, target, "FileName", propText(target, "FileName"), true);
            const auto directory = inputText(out, target, "StartDir", propText(target, "StartDir"));
            out << " invoke " << runtime("FasmDialog") << ",[h_main]," << (node.type == "SDialog") << ','
                << literal(propText(target, "Title")) << ',' << literal(propText(target, "Filter")) << ','
                << file << ',' << directory << ',' << callback(target, "onExecute") << ',' << callback(target, "onCancel") << '\n';
        } else if (!(node.type == "SerialPort" && serialWork(out, node, name)) && !localizationWork(out, node, name)) {
            throw std::runtime_error("Unsupported FASM2 Win64 input: " + node.type + '.' + name);
        }
    }
};
}

std::string generateFasm2(TCodeGenTools &tools, id_sdk root) { return Generator(tools).run(root); }
