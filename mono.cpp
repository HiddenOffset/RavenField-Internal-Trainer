#include "pch.h"
#include "mono.h"
#include "log.h"
#include <cstring>

namespace
{
    // FIELD_ATTRIBUTE_STATIC from the ECMA-335 field flags.
    constexpr uint32_t kFieldStatic = 0x10;

    using get_root_domain_t        = void*  (*)();
    using thread_attach_t          = void*  (*)(void* domain);
    using thread_detach_t          = void   (*)(void* thread);
    using image_loaded_t           = void*  (*)(const char* name);
    using class_from_name_t        = void*  (*)(void* image, const char* ns, const char* name);
    using class_get_fields_t       = void*  (*)(void* klass, void** iter);
    using class_get_nested_types_t = void*  (*)(void* klass, void** iter);
    using class_get_field_from_name_t = void* (*)(void* klass, const char* name);
    using class_get_parent_t       = void*  (*)(void* klass);
    using class_get_name_t         = const char* (*)(void* klass);
    using class_vtable_t           = void*  (*)(void* domain, void* klass);
    using vtable_static_data_t     = void*  (*)(void* vtable);
    using field_get_name_t         = const char* (*)(void* field);
    using field_get_offset_t       = uint32_t (*)(void* field);
    using field_get_flags_t        = uint32_t (*)(void* field);
    using field_get_type_t         = void*  (*)(void* field);
    using type_get_name_t          = char*  (*)(void* type);
    using free_t                   = void   (*)(void* ptr);
    using class_get_method_from_name_t = void* (*)(void* klass, const char* name, int paramCount);
    using compile_method_t         = void*  (*)(void* method);
    using runtime_invoke_t         = void*  (*)(void* method, void* obj, void** params, void** exc);
    using object_unbox_t           = void*  (*)(void* obj);
    using jit_info_table_find_t    = void*  (*)(void* domain, void* addr);
    using jit_info_code_start_t    = void*  (*)(void* info);
    using jit_info_code_size_t     = int    (*)(void* info);
    using class_get_methods_t      = void*  (*)(void* klass, void** iter);
    using method_get_name_t        = const char* (*)(void* method);
    using method_signature_t       = void*  (*)(void* method);
    using signature_param_count_t  = uint32_t (*)(void* signature);
    using signature_get_params_t   = void*  (*)(void* signature, void** iter);
    using gchandle_new_t           = uint32_t (*)(void* obj, int32_t pinned);
    using gchandle_free_t          = void   (*)(uint32_t handle);

    struct Api
    {
        get_root_domain_t        get_root_domain = nullptr;
        thread_attach_t          thread_attach = nullptr;
        thread_detach_t          thread_detach = nullptr;
        image_loaded_t           image_loaded = nullptr;
        class_from_name_t        class_from_name = nullptr;
        class_get_fields_t       class_get_fields = nullptr;
        class_get_nested_types_t class_get_nested_types = nullptr;
        class_get_field_from_name_t class_get_field_from_name = nullptr;
        class_get_parent_t       class_get_parent = nullptr;
        class_get_name_t         class_get_name = nullptr;
        class_vtable_t           class_vtable = nullptr;
        vtable_static_data_t     vtable_get_static_field_data = nullptr;
        field_get_name_t         field_get_name = nullptr;
        field_get_offset_t       field_get_offset = nullptr;
        field_get_flags_t        field_get_flags = nullptr;
        field_get_type_t         field_get_type = nullptr;
        type_get_name_t          type_get_name = nullptr;
        free_t                   free = nullptr;
        class_get_method_from_name_t class_get_method_from_name = nullptr;
        compile_method_t         compile_method = nullptr;
        runtime_invoke_t         runtime_invoke = nullptr;
        object_unbox_t           object_unbox = nullptr;
        jit_info_table_find_t    jit_info_table_find = nullptr;
        jit_info_code_start_t    jit_info_get_code_start = nullptr;
        jit_info_code_size_t     jit_info_get_code_size = nullptr;

        // Optional: only used to list methods in the dump.
        class_get_methods_t      class_get_methods = nullptr;
        method_get_name_t        method_get_name = nullptr;
        method_signature_t       method_signature = nullptr;
        signature_param_count_t  signature_get_param_count = nullptr;
        signature_get_params_t   signature_get_params = nullptr;   // also optional: parameter type checks
        gchandle_new_t           gchandle_new = nullptr;           // optional: bullet tracers
        gchandle_free_t          gchandle_free = nullptr;
    };

    Api g_api;
    bool g_ready = false;

    template <typename T>
    bool Resolve(HMODULE module, const char* name, T& out)
    {
        out = reinterpret_cast<T>(GetProcAddress(module, name));
        if (!out)
            logger::Error("mono export missing: %s", name);
        return out != nullptr;
    }

    void* FindNested(void* outer, const char* name)
    {
        void* iter = nullptr;
        while (void* nested = g_api.class_get_nested_types(outer, &iter))
        {
            if (strcmp(g_api.class_get_name(nested), name) == 0)
                return nested;
        }
        return nullptr;
    }
}

namespace mono
{
    bool Init()
    {
        if (g_ready) return true;

        HMODULE module = GetModuleHandleW(L"mono-2.0-bdwgc.dll");
        if (!module)
        {
            logger::Error("mono-2.0-bdwgc.dll is not loaded");
            return false;
        }

        bool ok = true;
        ok &= Resolve(module, "mono_get_root_domain", g_api.get_root_domain);
        ok &= Resolve(module, "mono_thread_attach", g_api.thread_attach);
        ok &= Resolve(module, "mono_thread_detach", g_api.thread_detach);
        ok &= Resolve(module, "mono_image_loaded", g_api.image_loaded);
        ok &= Resolve(module, "mono_class_from_name", g_api.class_from_name);
        ok &= Resolve(module, "mono_class_get_fields", g_api.class_get_fields);
        ok &= Resolve(module, "mono_class_get_nested_types", g_api.class_get_nested_types);
        ok &= Resolve(module, "mono_class_get_field_from_name", g_api.class_get_field_from_name);
        ok &= Resolve(module, "mono_class_get_parent", g_api.class_get_parent);
        ok &= Resolve(module, "mono_class_get_name", g_api.class_get_name);
        ok &= Resolve(module, "mono_class_vtable", g_api.class_vtable);
        ok &= Resolve(module, "mono_vtable_get_static_field_data", g_api.vtable_get_static_field_data);
        ok &= Resolve(module, "mono_field_get_name", g_api.field_get_name);
        ok &= Resolve(module, "mono_field_get_offset", g_api.field_get_offset);
        ok &= Resolve(module, "mono_field_get_flags", g_api.field_get_flags);
        ok &= Resolve(module, "mono_field_get_type", g_api.field_get_type);
        ok &= Resolve(module, "mono_type_get_name", g_api.type_get_name);
        ok &= Resolve(module, "mono_free", g_api.free);
        ok &= Resolve(module, "mono_class_get_method_from_name", g_api.class_get_method_from_name);
        ok &= Resolve(module, "mono_compile_method", g_api.compile_method);
        ok &= Resolve(module, "mono_runtime_invoke", g_api.runtime_invoke);
        ok &= Resolve(module, "mono_object_unbox", g_api.object_unbox);
        ok &= Resolve(module, "mono_jit_info_table_find", g_api.jit_info_table_find);
        ok &= Resolve(module, "mono_jit_info_get_code_start", g_api.jit_info_get_code_start);
        ok &= Resolve(module, "mono_jit_info_get_code_size", g_api.jit_info_get_code_size);

        // Optional (dump only): missing ones are logged but don't fail Init.
        Resolve(module, "mono_class_get_methods", g_api.class_get_methods);
        Resolve(module, "mono_method_get_name", g_api.method_get_name);
        Resolve(module, "mono_method_signature", g_api.method_signature);
        Resolve(module, "mono_signature_get_param_count", g_api.signature_get_param_count);
        Resolve(module, "mono_signature_get_params", g_api.signature_get_params);
        Resolve(module, "mono_gchandle_new", g_api.gchandle_new);
        Resolve(module, "mono_gchandle_free", g_api.gchandle_free);

        g_ready = ok;
        if (ok)
            logger::Info("mono API resolved (module %p)", module);
        return ok;
    }

    ThreadScope::ThreadScope()
    {
        if (!g_ready) return;
        void* domain = g_api.get_root_domain();
        if (!domain)
        {
            logger::Error("mono root domain is null");
            return;
        }
        thread_ = g_api.thread_attach(domain);
        if (!thread_)
            logger::Error("mono_thread_attach failed");
    }

    ThreadScope::~ThreadScope()
    {
        if (thread_)
            g_api.thread_detach(thread_);
    }

    Image* LoadedImage(const char* assemblyName)
    {
        return g_ready ? g_api.image_loaded(assemblyName) : nullptr;
    }

    Class* FindClass(Image* image, const char* nameSpace, const char* name)
    {
        if (!g_ready || !image) return nullptr;

        // "Outer/Inner": resolve the outer class, then walk its nested types.
        if (const char* slash = strchr(name, '/'))
        {
            char outerName[128]{};
            size_t len = static_cast<size_t>(slash - name);
            if (len >= sizeof(outerName)) return nullptr;
            memcpy(outerName, name, len);

            void* outer = g_api.class_from_name(image, nameSpace, outerName);
            return outer ? FindNested(outer, slash + 1) : nullptr;
        }

        return g_api.class_from_name(image, nameSpace, name);
    }

    const char* ClassName(Class* klass)  { return klass ? g_api.class_get_name(klass) : "?"; }
    Class* ParentClass(Class* klass)     { return klass ? g_api.class_get_parent(klass) : nullptr; }

    Field* FindField(Class* klass, const char* name)
    {
        return (g_ready && klass) ? g_api.class_get_field_from_name(klass, name) : nullptr;
    }

    Field* FieldAtOffset(Class* klass, uint32_t offset)
    {
        for (void* k = klass; k; k = g_api.class_get_parent(k))
        {
            void* iter = nullptr;
            while (void* field = g_api.class_get_fields(k, &iter))
            {
                if (!FieldIsStatic(field) && g_api.field_get_offset(field) == offset)
                    return field;
            }
        }
        return nullptr;
    }

    const char* FieldName(Field* field) { return g_api.field_get_name(field); }
    uint32_t FieldOffset(Field* field)  { return g_api.field_get_offset(field); }
    bool FieldIsStatic(Field* field)    { return (g_api.field_get_flags(field) & kFieldStatic) != 0; }

    void FieldTypeName(Field* field, char* out, size_t size)
    {
        if (!size) return;
        out[0] = '\0';
        void* type = g_api.field_get_type(field);
        if (!type) return;
        if (char* name = g_api.type_get_name(type))
        {
            strncpy_s(out, size, name, _TRUNCATE);
            g_api.free(name);
        }
    }

    void* StaticData(Class* klass)
    {
        if (!g_ready || !klass) return nullptr;
        void* vtable = g_api.class_vtable(g_api.get_root_domain(), klass);
        return vtable ? g_api.vtable_get_static_field_data(vtable) : nullptr;
    }

    Method* FindMethod(Class* klass, const char* name, int paramCount)
    {
        return (g_ready && klass) ? g_api.class_get_method_from_name(klass, name, paramCount) : nullptr;
    }

    void* CompileMethod(Method* method)
    {
        return (g_ready && method) ? g_api.compile_method(method) : nullptr;
    }

    bool MethodCodeRange(void* code, uintptr_t& start, size_t& size)
    {
        start = 0;
        size = 0;
        if (!g_ready || !code) return false;

        void* info = g_api.jit_info_table_find(g_api.get_root_domain(), code);
        if (!info) return false;

        start = reinterpret_cast<uintptr_t>(g_api.jit_info_get_code_start(info));
        const int codeSize = g_api.jit_info_get_code_size(info);
        size = codeSize > 0 ? static_cast<size_t>(codeSize) : 0;
        return start != 0 && size != 0;
    }

    bool Invoke(Method* method, void* object, void** params, void** result)
    {
        if (!g_ready || !method) return false;
        void* exception = nullptr;
        void* returned = g_api.runtime_invoke(method, object, params, &exception);
        if (result)
            *result = exception ? nullptr : returned;
        return exception == nullptr;
    }

    bool HandlesAvailable() { return g_ready && g_api.gchandle_new && g_api.gchandle_free; }

    uint32_t NewHandle(void* object)
    {
        return (HandlesAvailable() && object) ? g_api.gchandle_new(object, 0) : 0;
    }

    void FreeHandle(uint32_t handle)
    {
        if (handle && HandlesAvailable())
            g_api.gchandle_free(handle);
    }

    bool ParamTypeName(Method* method, int index, char* out, size_t size)
    {
        if (!size) return false;
        out[0] = '\0';
        if (!g_ready || !method || index < 0 || !g_api.method_signature || !g_api.signature_get_params)
            return false;
        void* signature = g_api.method_signature(method);
        if (!signature) return false;

        void* iter = nullptr;
        int i = 0;
        while (void* type = g_api.signature_get_params(signature, &iter))
        {
            if (i++ != index)
                continue;
            if (char* name = g_api.type_get_name(type))
            {
                strncpy_s(out, size, name, _TRUNCATE);
                g_api.free(name);
                return true;
            }
            return false;
        }
        return false;
    }

    void* Unbox(void* boxed)
    {
        return (g_ready && boxed) ? g_api.object_unbox(boxed) : nullptr;
    }

    void DumpClass(Class* klass, FILE* out)
    {
        if (!klass || !out) return;

        fprintf(out, "class %s\n", ClassName(klass));
        for (void* k = klass; k; k = g_api.class_get_parent(k))
        {
            if (k != klass)
                fprintf(out, "  -- inherited from %s\n", ClassName(k));

            void* iter = nullptr;
            while (void* field = g_api.class_get_fields(k, &iter))
            {
                char type[160];
                FieldTypeName(field, type, sizeof(type));
                fprintf(out, "  %s0x%-5X %-40s %s\n",
                        FieldIsStatic(field) ? "static " : "       ",
                        FieldOffset(field), FieldName(field), type);
            }
        }

        // Methods declared on the class itself (name and parameter count, as FindMethod takes them).
        if (g_api.class_get_methods && g_api.method_get_name)
        {
            fputs("  -- methods\n", out);
            void* iter = nullptr;
            while (void* method = g_api.class_get_methods(klass, &iter))
            {
                void* signature = g_api.method_signature ? g_api.method_signature(method) : nullptr;
                if (signature && g_api.signature_get_param_count)
                    fprintf(out, "         %s(%u)\n", g_api.method_get_name(method),
                            g_api.signature_get_param_count(signature));
                else
                    fprintf(out, "         %s(?)\n", g_api.method_get_name(method));
            }
        }
        fputc('\n', out);
    }
}
