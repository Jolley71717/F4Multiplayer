#pragma once

// Calls Papyrus (game script) methods on game objects. Calls are queued to the script
// VM and run asynchronously, so they take effect a frame or so later.
//
// The VM is called through CommonLibF4's IVirtualMachine. MSVC lays overloaded virtuals out in reverse declaration order,
// so an overload declared in the wrong place calls the slot next door, as CreateObject once did. Its slots now are those
// of the game's own table (BSScript::Internal::VirtualMachine's, +28FB520): CreateObject(name, out) 0x17 (+2119930, ID
// 2315144), CreateStruct 0x18 (+2119A40, ID 2315146), GetVariableValue(object, index, out) 0x25 (+211BDC0, ID 2315160),
// DispatchStaticCall 0x2C (+211CB20, ID 2315166) and DispatchMethodCall(object, ...) 0x2D (+211D030, ID 2315168).
namespace Papyrus
{
	// What a functor given to the VM's ForEachBoundObject answers. The engine goes on to the next bound script on 1 and
	// stops on 0: answered 0, it visited only the first of a gate's two scripts, which the two games bind in different
	// orders (the rig, 2026-10-20, dev command `scripts`). The libxse CommonLibF4 named 0 kContinue and 1 kStop; the
	// Dear-Modding fork swapped the names to the engine's (kStop 0, kContinue 1). The engine's numbers are what count,
	// so they are pinned here: a library that renames them again fails the build instead of the gates' script walk.
	// The other walks we use (a cell's references, a keyword list) are the library's own loops, which compare by name.
	inline constexpr auto BOUND_NEXT = RE::BSContainer::ForEachResult::kContinue;
	inline constexpr auto BOUND_DONE = RE::BSContainer::ForEachResult::kStop;
	static_assert(std::to_underlying(BOUND_NEXT) == 1 && std::to_underlying(BOUND_DONE) == 0);

	namespace detail
	{
		using ArgsFn = RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)>;
		using Callback = RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>;

		// Whether CommonLibF4's PackVariable packs a value of type T through the VM's CreateObject (or CreateStruct): a form,
		// an active effect or an alias (by pointer), an inventory object, a script struct, and any array or nullable holding
		// one. CallMethod's arguments must never be one. The packing makes and binds a script object for a form that has none,
		// which BoundObject leaves to its caller (a_create), and we have not run it in a game since the library put
		// CreateObject's slot right (the dev `storage` command crashed the game through the wrong one, 2026-11-04). Pass a
		// script object made by BoundObject through CallOn instead.
		template <class T>
		consteval bool PacksThroughCreate()
		{
			using U = std::remove_cvref_t<T>;
			if constexpr (std::is_pointer_v<U>) {
				using P = std::remove_cv_t<std::remove_pointer_t<U>>;
				return std::derived_from<P, RE::TESForm> || std::derived_from<P, RE::ActiveEffect> || std::derived_from<P, RE::BGSBaseAlias>;
			} else if constexpr (RE::BSScript::detail::inventory_type<U> || RE::BSScript::detail::wrapper_type<U>) {
				return true;
			} else if constexpr (requires { typename U::value_type; }) {
				if constexpr (std::is_same_v<U, std::remove_cvref_t<typename U::value_type>>) {
					return false;
				} else {
					return PacksThroughCreate<typename U::value_type>();  // an array's (or a nullable's) elements
				}
			} else {
				return false;
			}
		}

		static_assert(!PacksThroughCreate<bool>() && !PacksThroughCreate<std::int32_t>() && !PacksThroughCreate<float>() && !PacksThroughCreate<RE::BSFixedString>() &&
					  !PacksThroughCreate<std::string_view>() && !PacksThroughCreate<RE::BSTSmartPointer<RE::BSScript::Object>>());
		static_assert(PacksThroughCreate<RE::TESForm*>() && PacksThroughCreate<RE::Actor*>() && PacksThroughCreate<const RE::TESObjectREFR*>() &&
					  PacksThroughCreate<RE::BGSRefAlias*>() && PacksThroughCreate<std::vector<RE::TESForm*>>());
	}

	// The script object bound to a game object (T its script type, e.g. RE::Actor for actors), or null.
	// a_create: make a script object for the reference if none is bound (needed for references made
	// at runtime). Leave it off for calls that may hit many references: creating an object inside
	// the VM has crashed the game (BSScript VirtualMachine::CreateObject) on a mirrored NPC.
	// a_warn: warn of an object with no handle (off for a lookup the caller asks again and handles a miss of itself).
	template <class T>
	RE::BSTSmartPointer<RE::BSScript::Object> BoundObject(T* a_object, std::string_view a_scriptName, bool a_create, bool a_warn = true)
	{
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		if (!vm || !a_object) {
			return {};
		}

		const auto& handles = vm->GetObjectHandlePolicy();
		const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<T>(), a_object);
		if (handle == handles.EmptyHandle()) {
			if (a_warn) {
				REX::WARN("Papyrus: no handle for a {}", a_scriptName);
			}
			return {};
		}

		// Objects created at runtime may not have a script object bound yet.
		const RE::BSFixedString                   scriptName{ a_scriptName };
		RE::BSTSmartPointer<RE::BSScript::Object> object;
		if (!vm->FindBoundObject(handle, scriptName.c_str(), false, object, false) || !object) {
			if (!a_create) {
				return {};
			}
			if (!vm->CreateObject(scriptName, object) || !object) {
				REX::WARN("Papyrus: could not create {} object", a_scriptName);
				return {};
			}
			vm->GetObjectBindPolicy().BindObject(object, handle);
		}
		return object;
	}

	// A new struct of a script's (a_name as "Script#Struct"), its fields at their defaults; null if the VM has no such
	// struct (the script missing, say).
	inline RE::BSTSmartPointer<RE::BSScript::Struct> NewStruct(std::string_view a_name)
	{
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		RE::BSTSmartPointer<RE::BSScript::Struct> out;
		if (!vm || !vm->CreateStruct(RE::BSFixedString{ a_name }, out)) {
			return {};
		}
		return out;
	}

	// A struct's field by name, or null if it has none by that name.
	inline RE::BSScript::Variable* Field(RE::BSScript::Struct& a_struct, std::string_view a_name)
	{
		if (!a_struct.type) {
			return nullptr;
		}
		const auto& names = a_struct.type->varNameIndexMap;
		const auto  it = names.find(RE::BSFixedString{ a_name });
		return it != names.end() && it->second < a_struct.type->variables.size() ? &a_struct.variables[it->second] : nullptr;
	}

	// Calls a script's global function (a plugin's native one, say) with the arguments a_args fills in. a_callback,
	// if any, is told the result, or that the call was cancelled, later on one of the VM's threads. False if the
	// call could not be queued.
	inline bool CallStatic(std::string_view a_script, std::string_view a_function, const std::function<void(RE::BSScrapArray<RE::BSScript::Variable>&)>& a_args, const detail::Callback& a_callback = {})
	{
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		if (!vm) {
			return false;
		}
		const detail::ArgsFn args{ [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
			a_args(a_out);
			return true;
		} };
		return vm->DispatchStaticCall(RE::BSFixedString{ a_script }, RE::BSFixedString{ a_function }, args, a_callback);
	}

	// Calls a method on a script object (from BoundObject) with the arguments a_args fills in: script objects among them,
	// which CommonLibF4's own packing of a form would make unasked (see detail::PacksThroughCreate). False if it could not
	// be queued. a_callback, if any, is told once the call has run, or that the VM cancelled it, on one of the VM's threads.
	inline bool CallOn(const RE::BSTSmartPointer<RE::BSScript::Object>& a_self, std::string_view a_function, const std::function<void(RE::BSScrapArray<RE::BSScript::Variable>&)>& a_args,
		const detail::Callback& a_callback = {})
	{
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		if (!vm || !a_self) {
			return false;
		}
		const detail::ArgsFn args{ [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
			a_args(a_out);
			return true;
		} };
		return vm->DispatchMethodCall(a_self, RE::BSFixedString{ a_function }, args, a_callback);
	}

	// As CallMethod, and a_callback (if any) is told once the call has run (or that the VM cancelled it), later on one of
	// the VM's threads: what the call did has taken effect by then.
	template <class T, class... Args>
	bool CallMethodThen(const detail::Callback& a_callback, T* a_object, std::string_view a_scriptName, std::string_view a_function, bool a_create, Args... a_args)
	{
		// No form (or alias, effect, struct) among the arguments, as CommonLibF4's packing would make its script object
		// unasked (see detail::PacksThroughCreate). For example, this does not compile:
		//   Papyrus::CallMethod(ref, "ObjectReference", "AddItem", false, static_cast<RE::TESForm*>(item), 1, true);
		// Make the argument's script object with BoundObject and call through CallOn.
		static_assert((!detail::PacksThroughCreate<Args>() && ...), "Papyrus::CallMethod can't take a form, alias, effect or struct argument: use BoundObject and CallOn");
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		const auto object = BoundObject(a_object, a_scriptName, a_create);
		if (!vm || !object) {
			return false;
		}

		const detail::ArgsFn args{ [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
			a_out = RE::BSScript::detail::PackVariables(a_args...);
			return true;
		} };
		return vm->DispatchMethodCall(object, RE::BSFixedString{ a_function }, args, a_callback);
	}

	// T must be the object's script type (e.g. RE::Actor for actors). a_create: see BoundObject.
	template <class T, class... Args>
	bool CallMethod(T* a_object, std::string_view a_scriptName, std::string_view a_function, bool a_create, Args... a_args)
	{
		return CallMethodThen({}, a_object, a_scriptName, a_function, a_create, a_args...);
	}

	// A script variable of the object by name, a property's too (an auto property keeps its value in "::<name>_var"), or
	// null. The object's variables hold its types' in turn, the oldest parent's first. Read and written on the main thread,
	// as the game's own save does.
	inline RE::BSScript::Variable* Variable(RE::BSScript::Object& a_object, std::string_view a_name)
	{
		std::vector<const RE::BSScript::ObjectTypeInfo*> chain;
		for (const RE::BSScript::ObjectTypeInfo* type = a_object.type.get(); type; type = type->GetParent()) {
			chain.insert(chain.begin(), type);
		}
		const std::string plain{ a_name };
		const std::string mangled = std::format("::{}_var", a_name);
		std::uint32_t     offset = 0;
		for (const auto type : chain) {
			const auto infos = type->GetVariableIter();
			for (std::uint32_t i = 0; infos && i < type->GetNumVariables(); ++i) {
				const char* name = infos[i].name.c_str();
				if (name && (_stricmp(name, plain.c_str()) == 0 || _stricmp(name, mangled.c_str()) == 0)) {
					return std::addressof(a_object.variables[offset + i]);
				}
			}
			offset += type->GetNumVariables();
		}
		return nullptr;
	}
}
