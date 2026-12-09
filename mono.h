#pragma once
#include <cstdint>
#include <cstdio>

// Thin wrapper over the Mono embedding API exported by mono-2.0-bdwgc.dll (D4-A).
// Classes, fields and static data are looked up by name, so a game update that moves fields
// doesn't break us the way hardcoded offsets did.
namespace mono
{
    using Class = void;
    using Field = void;
    using Image = void;
    using Method = void;

    // Resolves the exports. Returns false if Mono isn't loaded or something is missing.
    bool Init();

    // Attaches the current (non-Unity) thread to Mono for the lifetime of the scope and
    // detaches on exit, so it never stays registered with the garbage collector.
    // Never use this on a thread Unity already owns (the main thread is attached already).
    class ThreadScope
    {
    public:
        ThreadScope();
        ~ThreadScope();
        explicit operator bool() const { return thread_ != nullptr; }
        ThreadScope(const ThreadScope&) = delete;
        ThreadScope& operator=(const ThreadScope&) = delete;
    private:
        void* thread_ = nullptr;
    };

    Image* LoadedImage(const char* assemblyName);   // e.g. "Assembly-CSharp"

    // `name` may be nested, written "Outer/Inner".
    Class* FindClass(Image* image, const char* nameSpace, const char* name);

    const char* ClassName(Class* klass);
    Class* ParentClass(Class* klass);

    // Searches the class and its parents.
    Field* FindField(Class* klass, const char* name);

    // Instance field declared at this object offset (class or parents), or nullptr.
    Field* FieldAtOffset(Class* klass, uint32_t offset);

    const char* FieldName(Field* field);
    uint32_t FieldOffset(Field* field);      // from object start (includes the 0x10 header)
    bool FieldIsStatic(Field* field);

    // Writes the type name, e.g. "System.Single", into `out`.
    void FieldTypeName(Field* field, char* out, size_t size);

    // Start of the class's static field storage in the root domain.
    void* StaticData(Class* klass);

    // Method declared on the class with this name and parameter count, or nullptr.
    Method* FindMethod(Class* klass, const char* name, int paramCount);

    // Native code address of the method (JIT-compiles it if the game hasn't run it yet).
    // Needs an attached thread.
    void* CompileMethod(Method* method);

    // Start and size of the JIT-compiled code containing `code` (from CompileMethod).
    bool MethodCodeRange(void* code, uintptr_t& start, size_t& size);

    // Calls a managed method (main thread only). `object` is null for static methods. `params` holds
    // pointers to each argument (for value types like Vector3, a pointer to the struct).
    // Returns false if it threw. `result` (optional) receives the returned object; value types
    // come back boxed, so use ReadResult.
    bool Invoke(Method* method, void* object, void** params, void** result = nullptr);

    // Copies a boxed value-type result (e.g. a Vector3) out of an Invoke result.
    template <typename T>
    bool ReadResult(void* boxed, T& out);

    void* Unbox(void* boxed);

    // GC handles: keep a managed object alive (and at the same address) while we hold its pointer.
    // NewHandle returns 0 on failure. Main thread or an attached thread.
    bool HandlesAvailable();
    uint32_t NewHandle(void* object);
    void FreeHandle(uint32_t handle);

    // Full type name of parameter `index` (from 0), e.g. "UnityEngine.HumanBodyBones". False if unknown.
    bool ParamTypeName(Method* method, int index, char* out, size_t size);

    // Writes every field of the class and its parents (name, offset, type, static).
    void DumpClass(Class* klass, FILE* out);

    template <typename T>
    bool ReadResult(void* boxed, T& out)
    {
        void* data = boxed ? Unbox(boxed) : nullptr;
        if (!data) return false;
        out = *static_cast<const T*>(data);
        return true;
    }
}
