// retail_ui_layout.cpp -- v182 (#5387): retail's UI layout state for Original View's retail UI host.
//
// Published: the login's world name (Client::m_worldName) and, for each gameplay window, the box the player module
// holds for it (PlayerModule::InqChatWindowOption), so Original View places retail's windows as this client keeps them.
// Applied: UE's request to move or resize a gameplay window, through the window's own MoveTo / ResizeTo, which clamp
// the box and store it in the module as a drag does; the client's own 0x01A1 save then carries it to the server.
// v195: also each window's saved visibility (0x1000008A), its live visibility and a chat window's two opacities, and
// UE's request to show or hide one of the eight windows that keep their visibility, through the window's own
// SetVisible (a floating chat's stores the module's byte at once; the client's logoff stores every one).
// Every call runs here, on the client's frame thread. Addresses and their live check: re/offsets/ui-layout-state.md.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>

#include "retail_ui_layout.h"

namespace {
    const uintptr_t CLIENT_INSTANCE_RVA = 0x4379E4u;   // Client::m_instance
    const uintptr_t CLIENT_WORLD_NAME_OFFSET = 0xA8u;  // Client::m_worldName (PStringBase<unsigned short>)
    const uintptr_t PLAYER_SYSTEM_RVA = 0x47119Cu;
    const uintptr_t PLAYER_ACCOUNT_ID_OFFSET = 0x1Cu;
    const uintptr_t PLAYER_MODULE_OFFSET = 0x34u;
    const uintptr_t PLAYER_IID_OFFSET = 0x1E8u;
    const uintptr_t LAYOUT_FILE_FLAG_OFFSET = 0x240u;
    const uintptr_t STRING_HASH_RVA = 0xFE440u; // PStringBase<char>::compute_hash
    const uintptr_t REF_BUFFER_LENGTH_OFFSET = 0x08u;
    const uintptr_t REF_BUFFER_DATA_OFFSET = 0x14u;
    const uintptr_t ELEMENT_MANAGER_RVA = 0x43E03Cu;   // UIElementManager instance
    const uintptr_t MANAGER_ROOT_OFFSET = 0x9Cu;
    const uintptr_t GET_CHILD_RECURSIVE_RVA = 0x63C00u;     // UIElement::GetChildRecursive, ret 4
    const uintptr_t INQ_CHAT_WINDOW_OPTION_RVA = 0x1D6690u; // PlayerModule::InqChatWindowOption, ret 0xC
    const uintptr_t ELEMENT_MOVE_TO_SLOT = 0x2Cu;           // UIElement::MoveTo, ret 8
    const uintptr_t ELEMENT_RESIZE_TO_SLOT = 0x30u;         // UIElement::ResizeTo, ret 8
    const uintptr_t INT_VALUE_GET_SLOT = 0x78u;             // an integer property value's getter, ret 4
    const uintptr_t ELEMENT_SET_VISIBLE_SLOT = 0x18u;       // UIElement::SetVisible, thiscall(this, bool), ret 4
    const uintptr_t ELEMENT_IS_VISIBLE_RVA = 0x603A0u;      // UIElement::IsVisible, thiscall(this) -> bool
    const uintptr_t BYTE_VALUE_VTABLE_RVA = 0x396ED0u;      // a byte property value (0x1000008A); the byte at +8
    const uintptr_t BYTE_VALUE_DATA_OFFSET = 0x8u;
    const uint32_t OPTION_VISIBILITY = 0x1000008Au;
    const uint32_t OPTION_X = 0x10000086u;
    const uint32_t OPTION_Y = 0x10000087u;
    const uint32_t OPTION_WIDTH = 0x10000088u;
    const uint32_t OPTION_HEIGHT = 0x10000089u;
    const uint32_t CHAT_LOG_ELEMENT = 0x10000011u;
    const uintptr_t CHAT_LOG_VTABLE_RVA = 0x39D198u;
    const uintptr_t IID_STRING_TAG_VTABLE_RVA = 0x39F120u;
    const uintptr_t CHAT_INTERFACE_ELEMENT_OFFSET = 0x4u;
    const uintptr_t CHAT_INTERFACE_WINDOW_ID = 0x5FCu;
    const uintptr_t CHAT_INTERFACE_LOG = 0x610u;
    const uintptr_t CHAT_INTERFACE_FILTER = 0x618u;
    const uintptr_t CHAT_INTERFACE_DEFAULT_OPACITY = 0x600u; // float, at rest
    const uintptr_t CHAT_INTERFACE_ACTIVE_OPACITY = 0x604u;  // float, pointer over or entry focused
    // The five chat windows are contiguous in WINDOWS, starting with Main.
    const uint32_t FIRST_CHAT_WINDOW = 1u;
    // Publish at most every this many frames, and at once after an applied request.
    const uint32_t PUBLISH_FRAMES = 15u;

    typedef void* (__thiscall *GetChildRecursiveFn)(void*, uint32_t);
    typedef bool (__thiscall *InqChatWindowOptionFn)(void*, uint32_t, uint32_t, void*);
    typedef void (__thiscall *TwoIntFn)(void*, int32_t, int32_t);
    typedef bool (__thiscall *GetIntFn)(void*, int32_t*);
    typedef bool (__thiscall *IsVisibleFn)(void*);
    typedef void (__thiscall *DeleteFn)(void*, uint32_t);
    using StringHashFn = uint32_t (__thiscall *)(const void*);

    // The gameplay layout's windows and their window ids (re/wire/ui-layout-state.md).
    struct FGameplayWindow { uint32_t element_id; uint32_t window_id; };
    const FGameplayWindow WINDOWS[AC_RETAIL_UI_WINDOW_COUNT] = {
        {0x1000049Au, 0x10u}, {0x10000601u, 0x08u}, {0x10000505u, 0x02u}, {0x1000050Eu, 0x03u},
        {0x1000050Fu, 0x04u}, {0x10000510u, 0x05u}, {0x100005F7u, 0x07u}, {0x100005FAu, 0x0Bu},
        {0x100006D5u, 0x11u}, {0x100005FDu, 0x06u}, {0x100005FFu, 0x09u}, {0x10000603u, 0x0Au},
        {0x10000611u, 0x0Cu}, {0x10000613u, 0x0Du}, {0x100006B5u, 0x0Fu}, {0x100006D2u, 0x0Eu},
    };

    AcBridgeShared* g_shared = nullptr;
    AcRetailUiLayout g_last{};
    AcRetailChatFilters g_last_chat_filters{};
    AcRetailSpellFormulaSeed g_last_spell_formula_seed{};
    AcRetailUiWindowDisplay g_last_display{};
    bool g_have_last = false;
    uint32_t g_generation = 0u;

    bool IsReadableRange(uintptr_t address, size_t bytes) {
        if (!address || !bytes || address + bytes < address) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        return address + bytes <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    }

    // A BaseProperty's descriptor or value: m_cRef at +4, deleted through vtable slot 0 with 1 when it reaches 0.
    void Release(void* counted) {
        if (!counted) return;
        uint32_t* refs = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(counted) + 4);
        if (--*refs == 0u) {
            DeleteFn destroy = **reinterpret_cast<DeleteFn**>(counted);
            destroy(counted, 1u);
        }
    }

    // One integer option of a window, as UpdateFromPlayerModule reads it: Inq into a zeroed BaseProperty, then the
    // value's getter.
    bool ReadOption(uintptr_t base, void* player_module, uint32_t window_id, uint32_t name, int32_t* out) {
        void* property[2] = {nullptr, nullptr}; // BaseProperty: descriptor, value
        InqChatWindowOptionFn inq = reinterpret_cast<InqChatWindowOptionFn>(base + INQ_CHAT_WINDOW_OPTION_RVA);
        bool read = false;
        if (inq(player_module, window_id, name, property) && property[1]) {
            GetIntFn get = *reinterpret_cast<GetIntFn*>(*reinterpret_cast<uintptr_t*>(property[1]) + INT_VALUE_GET_SLOT);
            read = get(property[1], out);
        }
        Release(property[0]);
        Release(property[1]);
        return read;
    }

    // A window's visibility byte (0x1000008A): Inq into a zeroed BaseProperty, then the byte of the value when the value
    // is the byte property's (its vtable checked first).
    bool ReadByteOption(uintptr_t base, void* player_module, uint32_t window_id, uint32_t name, uint32_t* out) {
        void* property[2] = {nullptr, nullptr}; // BaseProperty: descriptor, value
        InqChatWindowOptionFn inq = reinterpret_cast<InqChatWindowOptionFn>(base + INQ_CHAT_WINDOW_OPTION_RVA);
        bool read = false;
        if (inq(player_module, window_id, name, property) && property[1] &&
            *reinterpret_cast<const uintptr_t*>(property[1]) == base + BYTE_VALUE_VTABLE_RVA) {
            *out = *(static_cast<const uint8_t*>(property[1]) + BYTE_VALUE_DATA_OFFSET);
            read = true;
        }
        Release(property[0]);
        Release(property[1]);
        return read;
    }

    void ReadWorldName(uintptr_t base, AcRetailUiLayout* out) {
        const uintptr_t client = *reinterpret_cast<uintptr_t*>(base + CLIENT_INSTANCE_RVA);
        if (!client || !IsReadableRange(client + CLIENT_WORLD_NAME_OFFSET, sizeof(uintptr_t))) return;
        const uintptr_t characters = *reinterpret_cast<uintptr_t*>(client + CLIENT_WORLD_NAME_OFFSET);
        if (!characters || !IsReadableRange(characters, sizeof(uint16_t))) return;
        const uint16_t* name = reinterpret_cast<const uint16_t*>(characters);
        uint32_t length = 0u;
        while (length + 1u < AC_RETAIL_UI_WORLD_NAME_MAX &&
               IsReadableRange(characters + length * sizeof(uint16_t), sizeof(uint16_t)) && name[length]) {
            out->world_name[length] = name[length];
            ++length;
        }
        if (length) out->flags |= AC_RETAIL_UI_LAYOUT_WORLD_NAME;
    }

    void Gather(AcRetailUiLayout* out) {
        memset(out, 0, sizeof(*out));
        HMODULE module = AcClientModule();
        if (!module) return;
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        __try {
            ReadWorldName(base, out);
            const uintptr_t player_system = *reinterpret_cast<uintptr_t*>(base + PLAYER_SYSTEM_RVA);
            if (!player_system || !IsReadableRange(player_system, LAYOUT_FILE_FLAG_OFFSET + 1u)) return;
            void* player_module = reinterpret_cast<void*>(player_system + PLAYER_MODULE_OFFSET);
            if (*reinterpret_cast<const uint8_t*>(player_system + LAYOUT_FILE_FLAG_OFFSET)) {
                out->flags |= AC_RETAIL_UI_LAYOUT_FILE_FLAG;
            }
            for (uint32_t index = 0u; index < AC_RETAIL_UI_WINDOW_COUNT; ++index) {
                AcRetailUiWindowOptions& window = out->windows[index];
                window.element_id = WINDOWS[index].element_id;
                window.window_id = WINDOWS[index].window_id;
                // A field counts as retail's windows read it: both coordinates, or both sizes.
                if (ReadOption(base, player_module, window.window_id, OPTION_X, &window.x) &&
                    ReadOption(base, player_module, window.window_id, OPTION_Y, &window.y)) {
                    window.flags |= AC_RETAIL_UI_WINDOW_HAS_POSITION;
                } else {
                    window.x = window.y = 0;
                }
                if (ReadOption(base, player_module, window.window_id, OPTION_WIDTH, &window.width) &&
                    ReadOption(base, player_module, window.window_id, OPTION_HEIGHT, &window.height)) {
                    window.flags |= AC_RETAIL_UI_WINDOW_HAS_SIZE;
                } else {
                    window.width = window.height = 0;
                }
            }
            out->window_count = AC_RETAIL_UI_WINDOW_COUNT;
            out->flags |= AC_RETAIL_UI_LAYOUT_VALID;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            memset(out, 0, sizeof(*out));
        }
    }

    // The eight windows that keep their visibility in the module (re/wire/ui-layout-state.md): the main chat, the
    // floating chats, the toolbar, the indicators and the power bar.
    bool KeepsVisibility(uint32_t window_id) {
        switch (window_id) {
        case 0x02u: case 0x03u: case 0x04u: case 0x05u: case 0x08u: case 0x0Au: case 0x0Cu: case 0x0Du:
            return true;
        default:
            return false;
        }
    }

    void* FindGameplayElement(uintptr_t base, uint32_t element_id) {
        const uintptr_t manager = *reinterpret_cast<const uintptr_t*>(base + ELEMENT_MANAGER_RVA);
        if (!manager || !IsReadableRange(manager + MANAGER_ROOT_OFFSET, sizeof(void*))) return nullptr;
        void* root = *reinterpret_cast<void**>(manager + MANAGER_ROOT_OFFSET);
        GetChildRecursiveFn get_child = reinterpret_cast<GetChildRecursiveFn>(base + GET_CHILD_RECURSIVE_RVA);
        return root ? get_child(root, element_id) : nullptr;
    }

    // One row of the window display: the module's visibility byte, the element's IsVisible and, for the five chat
    // windows, the ChatInterface's resting and active opacities (the ChatInterface is the element - 4, its window id
    // checked first, as the chat filter read does).
    void GatherDisplayRow(uintptr_t base, void* player_module, uint32_t index, AcRetailUiWindowDisplayRow& row) {
        const FGameplayWindow& window = WINDOWS[index];
        row.element_id = window.element_id;
        __try {
            if (ReadByteOption(base, player_module, window.window_id, OPTION_VISIBILITY, &row.saved_visibility)) {
                row.flags |= AC_RETAIL_UI_DISPLAY_SAVED_VISIBILITY;
            } else {
                row.saved_visibility = 0u;
            }
            const uintptr_t element = reinterpret_cast<uintptr_t>(FindGameplayElement(base, window.element_id));
            if (!element) return;
            IsVisibleFn is_visible = reinterpret_cast<IsVisibleFn>(base + ELEMENT_IS_VISIBLE_RVA);
            row.live_visible = is_visible(reinterpret_cast<void*>(element)) ? 1u : 0u;
            row.flags |= AC_RETAIL_UI_DISPLAY_LIVE_VISIBLE;
            if (index < FIRST_CHAT_WINDOW || index >= FIRST_CHAT_WINDOW + AC_RETAIL_CHAT_WINDOW_COUNT) return;
            const uintptr_t chat = element - CHAT_INTERFACE_ELEMENT_OFFSET;
            if (*reinterpret_cast<const uint32_t*>(chat + CHAT_INTERFACE_WINDOW_ID) != window.window_id) return;
            row.default_opacity = *reinterpret_cast<const float*>(chat + CHAT_INTERFACE_DEFAULT_OPACITY);
            row.active_opacity = *reinterpret_cast<const float*>(chat + CHAT_INTERFACE_ACTIVE_OPACITY);
            row.flags |= AC_RETAIL_UI_DISPLAY_OPACITY;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            const uint32_t element_id = row.element_id;
            memset(&row, 0, sizeof(row));
            row.element_id = element_id;
        }
    }

    void GatherDisplay(AcRetailUiWindowDisplay* out) {
        memset(out, 0, sizeof(*out));
        HMODULE module = AcClientModule();
        if (!module) return;
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        void* player_module = nullptr;
        __try {
            const uintptr_t player_system = *reinterpret_cast<uintptr_t*>(base + PLAYER_SYSTEM_RVA);
            if (!player_system || !IsReadableRange(player_system, PLAYER_MODULE_OFFSET + 1u)) return;
            player_module = reinterpret_cast<void*>(player_system + PLAYER_MODULE_OFFSET);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return;
        }
        for (uint32_t index = 0u; index < AC_RETAIL_UI_WINDOW_COUNT; ++index) {
            GatherDisplayRow(base, player_module, index, out->windows[index]);
        }
    }

    bool SameLayout(const AcRetailUiLayout& left, const AcRetailUiLayout& right) {
        // Everything after the seqlock and the generation.
        const size_t skip = offsetof(AcRetailUiLayout, flags);
        return memcmp(reinterpret_cast<const uint8_t*>(&left) + skip, reinterpret_cast<const uint8_t*>(&right) + skip,
            sizeof(AcRetailUiLayout) - skip) == 0;
    }

    void Publish(AcBridgeShared* shared, const AcRetailUiLayout& value, const AcRetailChatFilters& filters,
        const AcRetailSpellFormulaSeed& spell_formula_seed, const AcRetailUiWindowDisplay& display) {
        AcRetailUiLayout& destination = shared->retail_ui.layout;
        volatile uint32_t* seq = &destination.seq;
        const uint32_t start = *seq & ~1u;
        *seq = start + 1u;
        MemoryBarrier();
        destination.generation = value.generation;
        const size_t skip = offsetof(AcRetailUiLayout, flags);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + skip, reinterpret_cast<const uint8_t*>(&value) + skip,
            sizeof(AcRetailUiLayout) - skip);
        shared->retail_chat_filters = filters;
        shared->retail_spell_formula_seed = spell_formula_seed;
        shared->retail_ui_display = display;
        MemoryBarrier();
        *seq = start + 2u;
    }

    const FGameplayWindow* FindGameplayWindow(uint32_t element_id) {
        for (const FGameplayWindow& window : WINDOWS) {
            if (window.element_id == element_id) return &window;
        }
        return nullptr;
    }

    // The window's own SetVisible (vtable +0x18), thiscall(this, bool) with one stack argument. Typed from the live
    // client, so ESP is restored by hand whatever the callee's cleanup.
    bool SafeSetVisible(uintptr_t fn, void* window, uint32_t shown) {
        __try {
            volatile uint32_t savedEsp = 0;
            __asm {
                mov  savedEsp, esp
                push shown
                mov  ecx, window
                call fn
                mov  esp, savedEsp
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    uint32_t ApplyWindowRequest(uint32_t op, uint32_t element_id, int32_t a, int32_t b) {
        const FGameplayWindow* gameplay_window = FindGameplayWindow(element_id);
        const bool known_op = op == AC_RETAIL_UI_WINDOW_OP_MOVE || op == AC_RETAIL_UI_WINDOW_OP_RESIZE ||
            op == AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE;
        // Only the eight windows that keep their visibility show or hide on request.
        if (!known_op || !gameplay_window ||
            (op == AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE && !KeepsVisibility(gameplay_window->window_id))) {
            return AC_RETAIL_UI_WINDOW_RESULT_REFUSED;
        }
        HMODULE module = AcClientModule();
        if (!module) return AC_RETAIL_UI_WINDOW_RESULT_NOT_FOUND;
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        __try {
            const uintptr_t manager = *reinterpret_cast<uintptr_t*>(base + ELEMENT_MANAGER_RVA);
            if (!manager || !IsReadableRange(manager + MANAGER_ROOT_OFFSET, sizeof(uintptr_t))) {
                return AC_RETAIL_UI_WINDOW_RESULT_NOT_FOUND;
            }
            void* root = *reinterpret_cast<void**>(manager + MANAGER_ROOT_OFFSET);
            if (!root) return AC_RETAIL_UI_WINDOW_RESULT_NOT_FOUND;
            GetChildRecursiveFn get_child = reinterpret_cast<GetChildRecursiveFn>(base + GET_CHILD_RECURSIVE_RVA);
            void* window = get_child(root, element_id);
            if (!window) return AC_RETAIL_UI_WINDOW_RESULT_NOT_FOUND;
            const uintptr_t vtable = *reinterpret_cast<uintptr_t*>(window);
            if (op == AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE) {
                const uintptr_t set_visible = *reinterpret_cast<const uintptr_t*>(vtable + ELEMENT_SET_VISIBLE_SLOT);
                return SafeSetVisible(set_visible, window, a != 0 ? 1u : 0u)
                    ? AC_RETAIL_UI_WINDOW_RESULT_APPLIED : AC_RETAIL_UI_WINDOW_RESULT_REFUSED;
            }
            // The window's own override: it clamps the box and stores it in the player module.
            TwoIntFn call = *reinterpret_cast<TwoIntFn*>(
                vtable + (op == AC_RETAIL_UI_WINDOW_OP_MOVE ? ELEMENT_MOVE_TO_SLOT : ELEMENT_RESIZE_TO_SLOT));
            call(window, a, b);
            return AC_RETAIL_UI_WINDOW_RESULT_APPLIED;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return AC_RETAIL_UI_WINDOW_RESULT_REFUSED;
        }
    }

    // UE writes the request's fields, then publish_seq; the answer is the result, then ack_seq.
    bool TickWindowRequest(AcBridgeShared* shared, bool in_world) {
        AcRetailUiWindowRequest& request = shared->retail_ui.request;
        const uint32_t publish = *reinterpret_cast<volatile uint32_t*>(&request.publish_seq);
        if (publish == request.ack_seq) return false;
        MemoryBarrier();
        const uint32_t result = in_world
            ? ApplyWindowRequest(request.op, request.element_id, request.a, request.b)
            : AC_RETAIL_UI_WINDOW_RESULT_NOT_FOUND;
        request.result = result;
        MemoryBarrier();
        *reinterpret_cast<volatile uint32_t*>(&request.ack_seq) = publish;
        return result == AC_RETAIL_UI_WINDOW_RESULT_APPLIED;
    }

    uint32_t PackChatChannel(float channel) {
        if (!(channel > 0.0f)) return 0u;
        if (channel >= 1.0f) return 255u;
        return static_cast<uint32_t>(channel * 255.0f);
    }

    bool ReadChatWindow(uintptr_t base, uint32_t element_id, AcRetailChatWindowHistory& out) {
        __try {
            void* window = FindGameplayElement(base, element_id);
            if (!window) return false;
            GetChildRecursiveFn get_child = reinterpret_cast<GetChildRecursiveFn>(base + GET_CHILD_RECURSIVE_RVA);
            const auto* log = static_cast<const uint8_t*>(get_child(window, CHAT_LOG_ELEMENT));
            if (!log || *reinterpret_cast<const uintptr_t*>(log) != base + CHAT_LOG_VTABLE_RVA) return false;
            const uint32_t count = *reinterpret_cast<const uint32_t*>(log + 0x61Cu);
            if (count > AC_RETAIL_CHAT_MAX_GLYPHS) return false;
            const uint8_t* glyph = *reinterpret_cast<const uint8_t* const*>(log + 0x614u);
            const uint8_t* expected_last = *reinterpret_cast<const uint8_t* const*>(log + 0x618u);
            const uint8_t* last = nullptr;
            for (uint32_t index = 0; index < count; ++index) {
                if (!glyph) return false;
                const float* rgba = reinterpret_cast<const float*>(glyph + 0x0Cu);
                const uintptr_t tag = *reinterpret_cast<const uintptr_t*>(glyph + 0x20u);
                AcRetailChatGlyph& destination = out.glyphs[index];
                destination.code_unit = *reinterpret_cast<const uint16_t*>(glyph);
                destination.argb = (PackChatChannel(rgba[3]) << 24u) | (PackChatChannel(rgba[0]) << 16u) |
                    (PackChatChannel(rgba[1]) << 8u) | PackChatChannel(rgba[2]);
                if (tag && *reinterpret_cast<const uintptr_t*>(tag) == base + IID_STRING_TAG_VTABLE_RVA) {
                    destination.flags = AC_RETAIL_CHAT_REPLY_LINK;
                }
                last = glyph;
                glyph = *reinterpret_cast<const uint8_t* const*>(glyph + 0x24u);
            }
            if (glyph || last != expected_last) return false;
            out.count = count;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool ReadChatFilter(uintptr_t base, const FGameplayWindow& window, uint64_t& out) {
        __try {
            const uintptr_t element = reinterpret_cast<uintptr_t>(FindGameplayElement(base, window.element_id));
            if (!element) return false;
            const uintptr_t chat = element - CHAT_INTERFACE_ELEMENT_OFFSET;
            if (*reinterpret_cast<const uint32_t*>(chat + CHAT_INTERFACE_WINDOW_ID) != window.window_id) return false;
            const uintptr_t log = *reinterpret_cast<const uintptr_t*>(chat + CHAT_INTERFACE_LOG);
            if (!log || *reinterpret_cast<const uintptr_t*>(log) != base + CHAT_LOG_VTABLE_RVA) return false;
            out = *reinterpret_cast<const uint64_t*>(chat + CHAT_INTERFACE_FILTER);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    AcRetailChatFilters GatherChatFilters(const AcBridgeShared& shared, uint32_t player) {
        AcRetailChatFilters filters{};
        const AcInventorySnapshotHeader& inventory = shared.inventory_extension.inventory.header;
        const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
        if (!base || !player || inventory.player_iid != player || !inventory.player_epoch) return filters;
        filters.player_iid = player;
        filters.player_epoch = inventory.player_epoch;
        for (uint32_t index = 0; index < AC_RETAIL_CHAT_WINDOW_COUNT; ++index) {
            if (ReadChatFilter(base, WINDOWS[FIRST_CHAT_WINDOW + index], filters.masks[index])) {
                filters.window_mask |= 1u << index;
            }
        }
        return filters;
    }

    AcRetailSpellFormulaSeed GatherSpellFormulaSeed(const AcBridgeShared& shared, uint32_t player) {
        const AcInventorySnapshotHeader& inventory = shared.inventory_extension.inventory.header;
        const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
        if (!base || !player || inventory.player_iid != player || !inventory.player_epoch) {
            return {};
        }
        __try {
            const uintptr_t system = *reinterpret_cast<const uintptr_t*>(base + PLAYER_SYSTEM_RVA);
            if (!system || *reinterpret_cast<const uint32_t*>(system + PLAYER_IID_OFFSET) != player) {
                return {};
            }
            // GetAppropriateSpellFormula takes its account ID from this PStringBase<char>.
            const void* account = reinterpret_cast<const void*>(system + PLAYER_ACCOUNT_ID_OFFSET);
            const uintptr_t buffer = *reinterpret_cast<const uintptr_t*>(account);
            if (!buffer) {
                return {};
            }
            const uint32_t length = *reinterpret_cast<const uint32_t*>(buffer + REF_BUFFER_LENGTH_OFFSET);
            const char* characters = reinterpret_cast<const char*>(buffer + REF_BUFFER_DATA_OFFSET);
            // The buffer length includes its NUL terminator.
            if (length <= 1u || length > 128u || !characters[0] || characters[length - 1u] != '\0') {
                return {};
            }
            const StringHashFn hash = reinterpret_cast<StringHashFn>(base + STRING_HASH_RVA);
            return {player, inventory.player_epoch, hash(account), 0u};
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return {};
        }
    }

    void PublishChatHistory(AcBridgeShared& shared, uint32_t request, uint32_t player, uint32_t epoch) {
        AcRetailChatSnapshot& snapshot = shared.retail_chat_history.snapshot;
        const uint32_t start = snapshot.seq & ~1u;
        snapshot.seq = start + 1u;
        MemoryBarrier();
        snapshot.request_seq = request;
        snapshot.player_iid = player;
        snapshot.player_epoch = epoch;
        snapshot.next_event_seq = shared.ui_events.seq;
        snapshot.window_mask = 0u;
        memset(snapshot.windows, 0, sizeof(snapshot.windows));
        if (player) {
            const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
            if (base) {
                for (uint32_t index = 0; index < AC_RETAIL_CHAT_WINDOW_COUNT; ++index) {
                    AcRetailChatWindowHistory& window = snapshot.windows[index];
                    if (ReadChatWindow(base, WINDOWS[FIRST_CHAT_WINDOW + index].element_id, window)) {
                        snapshot.window_mask |= 1u << index;
                    } else {
                        memset(&window, 0, sizeof(window));
                    }
                }
            }
        }
        MemoryBarrier();
        snapshot.seq = start + 2u;
    }
}

void AcBridge_RetailUiLayoutInitialize(AcBridgeShared* shared) {
    g_shared = shared;
    g_have_last = false;
    g_generation = 0u;
    memset(&g_last, 0, sizeof(g_last));
    g_last_chat_filters = {};
    g_last_spell_formula_seed = {};
    g_last_display = {};
    if (!shared) return;
    // A request left from an earlier bridge is not this client's to apply.
    shared->retail_ui.request.ack_seq = shared->retail_ui.request.publish_seq;
    Publish(shared, g_last, g_last_chat_filters, g_last_spell_formula_seed, g_last_display);
    PublishChatHistory(*shared, shared->retail_chat_history.request_seq, 0u, 0u);
}

void AcBridge_RetailUiLayoutShutdown() {
    if (g_shared) {
        AcRetailUiLayout empty{};
        Publish(g_shared, empty, {}, {}, {});
        PublishChatHistory(*g_shared, g_shared->retail_chat_history.request_seq, 0u, 0u);
    }
    g_shared = nullptr;
    g_have_last = false;
}

void AcBridge_TickRetailChatHistory(AcBridgeShared& shared) {
    const AcRetailChatHistory& history = shared.retail_chat_history;
    const AcBridgeFrame& frame = shared.buffers[static_cast<uint32_t>(shared.control.active_index) & 1u];
    const AcInventorySnapshotHeader& inventory = shared.inventory_extension.inventory.header;
    const uint32_t player = frame.header.player_object_id == inventory.player_iid ? inventory.player_iid : 0u;
    const uint32_t epoch = player ? inventory.player_epoch : 0u;
    const uint32_t request = history.request_seq;
    const AcRetailChatSnapshot& snapshot = history.snapshot;
    if (request != snapshot.request_seq) {
        // Leave an in-flight request pending while the player publication settles.
        if (epoch) {
            PublishChatHistory(shared, request, player, epoch);
        } else if (snapshot.player_iid) {
            PublishChatHistory(shared, snapshot.request_seq, 0u, 0u);
        }
    } else if (snapshot.player_iid && (snapshot.player_iid != player || snapshot.player_epoch != epoch)) {
        PublishChatHistory(shared, request, 0u, 0u);
    }
}

void AcBridge_TickRetailUiLayout(AcBridgeShared* shared, uint32_t player_iid, uint32_t frame) {
    if (!shared) return;
    const bool applied = TickWindowRequest(shared, player_iid != 0u);
    if (!applied && g_have_last && g_last_chat_filters.player_iid == player_iid && frame % PUBLISH_FRAMES != 0u) return;
    AcRetailUiLayout next{};
    AcRetailUiWindowDisplay display{};
    if (player_iid) {
        Gather(&next);
        GatherDisplay(&display);
    }
    const AcRetailChatFilters filters = GatherChatFilters(*shared, player_iid);
    const AcRetailSpellFormulaSeed spell_formula_seed = GatherSpellFormulaSeed(*shared, player_iid);
    if (g_have_last && SameLayout(next, g_last) &&
        memcmp(&filters, &g_last_chat_filters, sizeof(filters)) == 0 &&
        memcmp(&spell_formula_seed, &g_last_spell_formula_seed, sizeof(spell_formula_seed)) == 0 &&
        memcmp(&display, &g_last_display, sizeof(display)) == 0) {
        return;
    }
    next.generation = ++g_generation;
    Publish(shared, next, filters, spell_formula_seed, display);
    g_last = next;
    g_last_chat_filters = filters;
    g_last_spell_formula_seed = spell_formula_seed;
    g_last_display = display;
    g_have_last = true;
}
