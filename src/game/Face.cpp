#include "game/Face.h"
#include "Runtime.h"

#include "Config.h"
#include "game/BoneStrengths.h"
#include "game/EngineRefs.h"
#include "game/HookChain.h"
#include "trace/Mark.h"

namespace Face
{
	namespace
	{
		namespace Tint = RE::BGSCharacterTint;

		std::uint32_t made = 0;
		std::uint32_t rejected = 0;
		std::uint32_t rebuilds = 0;
		std::uint32_t built = 0;
		std::uint32_t gaveUpNoHead = 0;
		std::uint32_t gaveUpOurs = 0;
		std::uint32_t repairs = 0;
		std::uint32_t full = 0;
		std::uint32_t strengths = 0;  // copies whose bone sculpt strength was the settler's, and was set to ours
		// The engine's write of the strength an NPC's bone sculpt is drawn at (FaceHeads.h), +654DC0: the NPC, the strength.
		constexpr REL::ID SET_BONE_STRENGTH{ 2207415 };
		// Which pieces to apply, when the dev set them (facemask); else the ini decides (Parts).
		std::optional<std::uint32_t> parts;

		// The engine's "prebuilt head?" check (FaceHeads.h), BSFaceGenManager's +6DF3A0, and the six calls to it.
		constexpr REL::ID USES_PREPROCESSED_HEAD{ 969238, 2209308, 2209308 };

		struct Site
		{
			REL::ID        function;
			std::ptrdiff_t offset;
		};
		constexpr std::array<Site, 6> SITES{ {
			{ REL::ID{ 0, 0, 2192002 }, 0x191 },           // the head task's processing, QueuedHead +2CC280: a runtime head?
			{ REL::ID{ 134537, 2207435, 2207435 }, 0x3B },  // TESNPC's head part update +655910: skipped for a prebuilt head
			{ REL::ID{ 0, 0, 2209307 }, 0xA7 },            // BSFaceGenManager's head data queue +6DED10: head part meshes, or FaceGen textures
			{ REL::ID{ 0, 0, 2209326 }, 0x63 },            // BSFaceGenPendingHeadData::DoOnQueueMe +6E0E50: the FaceGen nif asked for, or not
			{ REL::ID{ 0, 0, 2209355 }, 0x62 },            // the head build +6E25A0: the FaceGen nif loaded...
			{ REL::ID{ 0, 0, 2209355 }, 0x88 },            // ... or, with none, no head at all; else the head built from its parts
		} };

		FaceHeads::Copies<512>       copies;  // our copies with their own head
		bool                         patched = false;
		bool (*usesPreprocessed)(RE::TESNPC*) = nullptr;  // the engine's check, as the six sites called it
		std::atomic<std::uint32_t>   toldNo{ 0 };       // times the engine was told one of ours builds its head (any thread)

		// Every call to the check comes here (the head task runs on the engine's loader threads too): nothing in it
		// may throw or lock.
		bool UsesPreprocessedHead(RE::TESNPC* a_npc)
		{
			auto root = a_npc;
			while (root && root->faceNPC) {
				root = root->faceNPC;  // as the engine's check goes: the face comes from the end of the template chain
			}
			if (root && copies.Contains(reinterpret_cast<std::uintptr_t>(root), root->GetFormID())) {
				toldNo.fetch_add(1, std::memory_order_relaxed);
				return false;  // built at runtime, from its head parts: the player's path
			}
			return usesPreprocessed(a_npc);
		}

		std::atomic<std::uint32_t> tintsMisfit{ 0 };  // friends' tint layers left out: not of their template's class (the first logged)
		std::atomic<std::uint32_t> tintsUnknown{ 0 };  // friends' tint layers that draw left out: their template is not in our race (a mod we lack; the first logged)
		std::atomic<std::uint32_t> devTintPad{ 0 };  // dev: blank layers put ahead of our own (SetDevTintPad)

		std::uint32_t IdOf(const RE::TESForm* a_form)
		{
			return a_form ? a_form->GetFormID() : 0;
		}

		// The race's tint template entry with this ID (what a tint layer refers to).
		Tint::Template::Entry* FindTemplate(RE::TESRace* a_race, bool a_female, std::uint16_t a_id)
		{
			const auto data = a_race ? a_race->faceRelatedData[a_female ? 1 : 0] : nullptr;
			const auto groups = data && data->tintingTemplate ? &data->tintingTemplate->groups : nullptr;
			if (!groups) {
				return nullptr;
			}
			for (const auto group : *groups) {
				if (!group) {
					continue;
				}
				for (const auto entry : group->entries) {
					if (entry && entry->uniqueID == a_id) {
						return entry;
					}
				}
			}
			return nullptr;
		}

		// The class of a tint template entry, by its vtable.
		FaceHeads::TintClass ClassOf(const Tint::Template::Entry* a_template)
		{
			const auto vtable = *reinterpret_cast<const std::uintptr_t*>(a_template);
			if (vtable == RE::VTABLE::BGSCharacterTint__Template__Mask[0].address()) {
				return FaceHeads::TintClass::kMask;
			}
			if (vtable == RE::VTABLE::BGSCharacterTint__Template__Palette[0].address()) {
				return FaceHeads::TintClass::kPalette;
			}
			if (vtable == RE::VTABLE::BGSCharacterTint__Template__TextureSet[0].address()) {
				return FaceHeads::TintClass::kTextureSet;
			}
			return FaceHeads::TintClass::kOther;
		}

		// Dev (SetDevTintPad): up to a_count blank layers ahead of a_tints, one on each of our race's templates (of the
		// three classes a layer travels as) that a_tints does not use, in the race's own order.
		std::uint32_t PadTints(RE::TESNPC* a_npc, std::vector<Protocol::FaceTint>& a_tints, std::uint32_t a_count)
		{
			const auto race = a_npc ? a_npc->GetFormRace() : nullptr;
			const auto data = race ? race->faceRelatedData[a_npc->IsFemale() ? 1 : 0] : nullptr;
			const auto groups = data && data->tintingTemplate ? &data->tintingTemplate->groups : nullptr;
			if (!groups) {
				return 0;
			}
			std::vector<Protocol::FaceTint> pad;
			for (const auto group : *groups) {
				if (!group) {
					continue;
				}
				for (const auto entry : group->entries) {
					if (pad.size() >= a_count) {
						break;
					}
					const auto kind = entry ? ClassOf(entry) : FaceHeads::TintClass::kOther;
					const auto used = [&](const Protocol::FaceTint& a_tint) { return a_tint.templateId == entry->uniqueID; };
					if (kind == FaceHeads::TintClass::kOther || std::ranges::any_of(a_tints, used) || std::ranges::any_of(pad, used)) {
						continue;
					}
					Protocol::FaceTint blank{ entry->uniqueID, static_cast<std::uint8_t>(kind), 0, 0, 0 };
					if (kind == FaceHeads::TintClass::kPalette) {
						// A palette layer names one of its template's own swatches (its default, as the face editor
						// starts it), so the friend's game never looks up a swatch the template lacks. None: skipped.
						const auto& swatches = static_cast<const Tint::Template::Palette*>(entry)->colorValues;
						if (swatches.empty()) {
							continue;
						}
						const auto  index = static_cast<const Tint::Template::Palette*>(entry)->defaultIndex;
						const auto& swatch = swatches[index < swatches.size() ? index : 0];
						blank.swatch = swatch.swatchID;
						blank.color = swatch.color ? swatch.color->color : 0;
					}
					pad.push_back(blank);
				}
			}
			a_tints.insert(a_tints.begin(), pad.begin(), pad.end());
			return static_cast<std::uint32_t>(pad.size());
		}

		// A tint layer as the game would make it: the right class (by vtable), pointing at its template.
		Tint::Entry* MakeTint(const Protocol::FaceTint& a_tint, Tint::Template::Entry* a_template)
		{
			const bool palette = a_tint.type == 1;
			const auto size = palette ? sizeof(Tint::PaletteEntry) : sizeof(Tint::Entry);
			const auto memory = RE::calloc(1, size);
			if (!memory) {
				return nullptr;
			}
			const auto& vtable = a_tint.type == 0 ? RE::VTABLE::BGSCharacterTint__MaskEntry :
			                     palette           ? RE::VTABLE::BGSCharacterTint__PaletteEntry :
			                                         RE::VTABLE::BGSCharacterTint__TextureSetEntry;
			*static_cast<std::uintptr_t*>(memory) = vtable[0].address();
			const auto entry = static_cast<Tint::Entry*>(memory);
			entry->templateEntry = a_template;
			entry->idLink = a_tint.templateId;
			entry->tintingValue = a_tint.value;
			if (palette) {
				const auto p = static_cast<Tint::PaletteEntry*>(entry);
				p->tintingColor = a_tint.color;
				p->swatchID = a_tint.swatch;
			}
			return entry;
		}
	}

	bool Install()
	{
		// The offsets in SITES are 1.11.240's: a runtime given these IDs needs its calls read again too, not only the IDs.
		static_assert(SITES.size() == 6);
		static const Runtime::Feature feature{ "Face", { USES_PREPROCESSED_HEAD, SITES[0].function, SITES[1].function, SITES[2].function, SITES[3].function,
			SITES[4].function, SITES[5].function } };
		if (!feature.On()) {
			return false;
		}
		const auto target = *Runtime::TryAddress(USES_PREPROCESSED_HEAD);
		std::array<std::uintptr_t, SITES.size()>               at{};
		std::array<std::array<std::uint8_t, 5>, SITES.size()> bytes{};
		for (std::size_t i = 0; i < SITES.size(); ++i) {
			at[i] = HookChain::Site(SITES[i].function.id(), SITES[i].offset, target);
			std::memcpy(bytes[i].data(), reinterpret_cast<const void*>(at[i]), bytes[i].size());
		}
		// Each call may hold another plugin's hook of the function instead. When every one holds that same hook, ours goes in
		// front of it at each and calls it (the calls share one original).
		std::array<HookChain::Found, std::tuple_size_v<decltype(at)>> found{};
		for (std::size_t i = 0; i < found.size(); ++i) {
			found[i] = HookChain::AtCall(at[i], target);
		}
		const auto sites = FaceHeads::Check(bytes, at, target);
		if (!HookChain::Common(found)) {
			REX::WARN("Face: {} of the {} calls to the engine's prebuilt-head check are not where 1.11.240 has them (another plugin's patch?); none patched, so friends wear the settler's face", sites.total - sites.calling, sites.total);
			return false;
		}
		auto& trampoline = REL::GetTrampoline();
		for (const auto& one : found) {
			HookChain::Note(one, "Face: a call of the prebuilt-head check");
		}
		for (const auto site : at) {
			// The same function at each site: the first patch's answer is the original.
			const auto original = trampoline.write_call<5>(site, &UsesPreprocessedHead);
			if (!usesPreprocessed) {
				usesPreprocessed = reinterpret_cast<bool (*)(RE::TESNPC*)>(original);
			}
		}
		patched = true;
		REX::INFO("Face: the engine builds our stand-in copies' heads at runtime, as it builds the player's ({} calls patched)", at.size());
		return true;
	}

	bool Patched()
	{
		return patched;
	}

	Protocol::Face Read(RE::TESNPC* a_npc)
	{
		Protocol::Face face;
		if (!a_npc) {
			return face;
		}
		face.female = a_npc->IsFemale();
		// A mod can put another race on our character for a while (Workshop Plus does to let you fly in workshop mode). Friends
		// go on seeing our own face: that switch (+6534F0, ID 2207385) leaves the character's own head parts as they are and
		// lists the other race's apart, by NPC. So the own parts are read, never that list: CommonLibF4 has its address and
		// its entries wrong (the engine's own look, +65EDE0, ID 2207500), and GetHeadParts(true) crashed the game there.
		const auto player = RE::PlayerCharacter::GetSingleton();
		face.race = FaceHeads::OwnRace(IdOf(a_npc->GetFormRace()), player && player->GetNPC() == a_npc ? IdOf(player->charGenRace) : 0);
		std::size_t partsLeft = 0;
		for (const auto part : a_npc->GetHeadParts(false)) {
			if (!part) {
				continue;
			}
			if (face.headParts.size() < Protocol::MAX_FACE_HEAD_PARTS) {
				face.headParts.push_back(part->GetFormID());
			} else {
				++partsLeft;
			}
		}
		static std::size_t partsLeftOut = 0;
		if (partsLeft != partsLeftOut) {
			partsLeftOut = partsLeft;
			if (partsLeft) {
				REX::WARN("Face: {} head parts over the limit of {} are not sent", partsLeft, Protocol::MAX_FACE_HEAD_PARTS);
			}
		}
		if (const auto head = a_npc->headRelatedData) {
			face.hairColor = IdOf(head->hairColor);
			face.facialHairColor = IdOf(head->facialHairColor);
			face.faceDetails = IdOf(head->faceDetails);
		}
		// A value that is no finite number (a broken save, a mod's slider) is sent as none (0), or its morph or bone left
		// out: friends' games refuse a whole face for one, and as no such value equals itself, every check found the face
		// changed and sent it again.
		face.weight[0] = Protocol::FiniteOr(a_npc->morphWeight.x, 0.0f);
		face.weight[1] = Protocol::FiniteOr(a_npc->morphWeight.y, 0.0f);
		face.weight[2] = Protocol::FiniteOr(a_npc->morphWeight.z, 0.0f);
		if (const auto sliders = a_npc->morphRegionSliderValues) {
			for (const float v : *sliders) {
				if (face.sliders.size() < Protocol::MAX_FACE_SLIDERS) {
					face.sliders.push_back(Protocol::FiniteOr(v, 0.0f));
				}
			}
		}
		if (const auto morphs = a_npc->morphSliderValues) {
			for (const auto& [id, v] : *morphs) {
				if (Protocol::Finite(v)) {
					face.morphs.push_back({ id, v });
				}
			}
			// In one order whatever the map's: the face is compared each check, and a differing one goes out again.
			// Sorted before the cut, so a face over the limit loses the same (highest) ids each time.
			// Read runs every second: said once per change in the count.
			static std::size_t morphsLeftOut = 0;
			const auto         left = FaceHeads::SortAndCap(face.morphs, Protocol::MAX_FACE_MORPHS, &Protocol::FaceMorph::id);
			if (left != morphsLeftOut) {
				morphsLeftOut = left;
				if (left) {
					REX::WARN("Face: {} sculpt sliders, {} over the limit of {} are not sent", face.morphs.size() + left, left, Protocol::MAX_FACE_MORPHS);
				}
			}
		}
		if (const auto bones = a_npc->facialBoneRegionSliderValues) {
			for (const auto& [region, t] : *bones) {
				Protocol::FaceBone b;
				b.region = region;
				b.position[0] = t.position.x, b.position[1] = t.position.y, b.position[2] = t.position.z;
				b.rotation[0] = t.rotation.x, b.rotation[1] = t.rotation.y, b.rotation[2] = t.rotation.z;
				b.scale[0] = t.scale.x, b.scale[1] = t.scale.y, b.scale[2] = t.scale.z;
				if (Protocol::Finite(b.position) && Protocol::Finite(b.rotation) && Protocol::Finite(b.scale)) {
					face.bones.push_back(b);
				}
			}
			static std::size_t bonesLeftOut = 0;
			const auto         left = FaceHeads::SortAndCap(face.bones, Protocol::MAX_FACE_BONES, &Protocol::FaceBone::region);
			if (left != bonesLeftOut) {
				bonesLeftOut = left;
				if (left) {
					REX::WARN("Face: {} bone regions, {} over the limit of {} are not sent", face.bones.size() + left, left, Protocol::MAX_FACE_BONES);
				}
			}
		}
		if (const auto tints = a_npc->tintingData) {
			for (const auto entry : tints->entriesA) {
				if (!entry) {
					continue;
				}
				Protocol::FaceTint t;
				t.templateId = entry->idLink;
				t.type = static_cast<std::uint8_t>(entry->GetType());
				t.value = entry->tintingValue;
				if (t.type == 1) {
					const auto p = static_cast<Tint::PaletteEntry*>(entry);
					t.color = p->tintingColor;
					t.swatch = p->swatchID;
				}
				if (t.type <= 2) {
					face.tints.push_back(t);
				}
			}
			if (const auto pad = devTintPad.load(); pad > 0) {
				PadTints(a_npc, face.tints, pad);
			}
			// The layers that draw go first (FaceHeads::DrawnFirstAndCap): cut in the game's order, a makeup mod's layers
			// past the first MAX_FACE_TINTS never reached a friend.
			static std::size_t tintsLeftOut = 0;
			const auto         all = face.tints.size();
			const auto left = FaceHeads::DrawnFirstAndCap(face.tints, Protocol::MAX_FACE_TINTS, [](const Protocol::FaceTint& a_tint) { return a_tint.value > 0; });
			if (left != tintsLeftOut) {
				tintsLeftOut = left;
				if (left) {
					REX::WARN("Face: {} tint layers, {} of those that draw over the limit of {} are not sent", all, left, Protocol::MAX_FACE_TINTS);
				}
			}
		}
		face.bodyTint[0] = static_cast<std::uint8_t>(a_npc->bodyTintColorR);
		face.bodyTint[1] = static_cast<std::uint8_t>(a_npc->bodyTintColorG);
		face.bodyTint[2] = static_cast<std::uint8_t>(a_npc->bodyTintColorB);
		face.bodyTint[3] = static_cast<std::uint8_t>(a_npc->bodyTintColorA);
		// Its own skin, if any: a LooksMenu skin override puts the template's skin here (with its face texture set and
		// head parts, which travel above).
		face.skin = IdOf(a_npc->formSkin);
		return face;
	}

	bool MarkCopy(RE::TESNPC* a_copy)
	{
		if (!a_copy || !patched) {
			return false;
		}
		if (!copies.Add(reinterpret_cast<std::uintptr_t>(a_copy), a_copy->GetFormID())) {
			++full;
			return false;
		}
		return true;
	}

	void ForgetCopies()
	{
		copies.Clear();
	}

	std::uint32_t Parts()
	{
		return FaceHeads::Parts(Config::Get().friendFaces, parts, patched);
	}

	void SetParts(std::uint32_t a_mask)
	{
		parts = a_mask;
	}

	std::uint32_t SetDevTintPad(std::uint32_t a_count)
	{
		devTintPad = 0;
		if (a_count == 0) {
			return 0;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto npc = player ? player->GetNPC() : nullptr;
		auto       tints = Read(npc).tints;
		const auto added = PadTints(npc, tints, a_count);
		devTintPad = added;
		return added;
	}

	RE::TESNPC* MakeBase(RE::TESNPC* a_base, const Protocol::Face& a_face, std::uint32_t& a_parts)
	{
		const auto race = a_base ? a_base->GetFormRace() : nullptr;
		if (!race || race->GetFormID() != a_face.race) {
			++rejected;
			return nullptr;
		}
		const auto npc = static_cast<RE::TESNPC*>(a_base->CreateDuplicateForm(false, nullptr));
		if (!npc) {
			++rejected;
			return nullptr;
		}
		// No outfit of its own: a stand-in wears what its friend wears and nothing else (Equipment::Apply empties it first).
		// The duplicate came with the settler's default outfit (Wastelander01 on both default settlers), and the engine rolls
		// an actor's outfit again whenever it holds none of that outfit's items (RolledGear.h): a friend in armor pieces with
		// nothing on the body was shown in the settler's clothes in every other game, while their own game showed them
		// without. Only this runtime copy loses it; the settler and every reference placed from it keep theirs.
		const auto outfit = npc->defOutfit;
		npc->defOutfit = nullptr;
		npc->sleepOutfit = nullptr;
		// Marked before the look goes on: its head is the engine's to build at runtime (FaceHeads.h), from what follows.
		if (OwnHead(a_parts) && patched && !copies.Add(reinterpret_cast<std::uintptr_t>(npc), npc->GetFormID())) {
			++full;
			REX::WARN("Face: {} copies already have their own head this session; {:08X} gets the settler's face", copies.Size(), npc->GetFormID());
			a_parts = BODY_ONLY;
		}
		if (a_face.female) {
			npc->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kFemale);
		} else {
			npc->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kFemale);
		}

		// Head parts: only ones that exist here (same load order, so all should).
		std::vector<RE::BGSHeadPart*> headParts;
		for (const auto id : a_face.headParts) {
			if (const auto part = RE::TESForm::GetFormByID<RE::BGSHeadPart>(id)) {
				headParts.push_back(part);
			}
		}
		if (!headParts.empty() && (a_parts & kHeadParts)) {
			const auto array = RE::calloc<RE::BGSHeadPart*>(headParts.size());
			std::ranges::copy(headParts, array);
			npc->headParts = array;
			npc->numHeadParts = static_cast<std::int8_t>(headParts.size());
		}

		// Hair and beard colours, and the complexion (the skin detail texture set the engine lays the tints over).
		const auto head = (a_parts & kHairColors) ? RE::calloc<RE::TESNPC::HeadRelatedData>(1) : nullptr;
		if (head) {
			if (a_base->headRelatedData) {
				*head = *a_base->headRelatedData;
			}
			head->hairColor = RE::TESForm::GetFormByID<RE::BGSColorForm>(a_face.hairColor);
			head->facialHairColor = RE::TESForm::GetFormByID<RE::BGSColorForm>(a_face.facialHairColor);
			if (const auto details = RE::TESForm::GetFormByID<RE::BGSTextureSet>(a_face.faceDetails)) {
				head->faceDetails = details;
			}
			npc->headRelatedData = head;
		}

		bool skin = false;
		if (a_parts & kBody) {
			npc->morphWeight = { a_face.weight[0], a_face.weight[1], a_face.weight[2] };
			// Their skin, when they have one of their own (a LooksMenu skin override): only one that is a skin here (same
			// load order, so it should be). Without one the settler's stays, the race's as a rule.
			if (const auto armor = a_face.skin ? RE::TESForm::GetFormByID<RE::TESObjectARMO>(a_face.skin) : nullptr) {
				npc->formSkin = armor;
				skin = true;
			}
		}

		std::size_t sliderCount = 0;
		if (a_parts & kSliders) {
			// Never an empty array: the engine indexes it by body region unchecked (FaceHeads::RegionSliders).
			const auto values = FaceHeads::RegionSliders(a_face.sliders);
			RE::BSTArray<float>* sliders = nullptr;
			if (!values.empty()) {
				sliders = new RE::BSTArray<float>();
				for (const float v : values) {
					sliders->push_back(v);
				}
			}
			sliderCount = values.size();
			npc->morphRegionSliderValues = sliders;
			const auto morphs = EngineRefs::New<RE::BSTHashMap<std::uint32_t, float>>();
			if (!morphs) {
				return nullptr;
			}
			for (const auto& m : a_face.morphs) {
				morphs->insert({ m.id, m.value });
			}
			npc->morphSliderValues = morphs;
		}

		std::string strength;
		if (a_parts & kBones) {
			const auto bones = EngineRefs::New<RE::BSTHashMap<std::uint32_t, RE::BGSCharacterMorph::Transform>>();
			if (!bones) {
				return nullptr;
			}
			for (const auto& b : a_face.bones) {
				RE::BGSCharacterMorph::Transform t;
				t.position = { b.position[0], b.position[1], b.position[2] };
				t.rotation = { b.rotation[0], b.rotation[1], b.rotation[2] };
				t.scale = { b.scale[0], b.scale[1], b.scale[2] };
				bones->insert({ b.region, t });
			}
			npc->facialBoneRegionSliderValues = bones;
			// Drawn at the strength their own game draws them at, not the settler's the duplicate came with (FaceHeads.h).
			const auto  player = RE::PlayerCharacter::GetSingleton();
			const auto  ours = player ? player->GetNPC() : nullptr;
			const float want = FaceHeads::BoneStrength(ours ? BoneStrengths::Of(*ours) : FaceHeads::NO_BONE_STRENGTH);
			const float had = BoneStrengths::Of(*npc);
			if (had != want) {
				static REL::Relocation<void (*)(RE::TESNPC*, float)> setStrength{ SET_BONE_STRENGTH };
				setStrength(npc, want);
				++strengths;
			}
			strength = std::format(", bone sculpt drawn at strength {:.2f} (the copy came with {:.2f}, ours is {:.2f})", BoneStrengths::Of(*npc), had, want);
		}

		std::size_t tintCount = 0;
		if (a_parts & kTints) {
			const auto tints = EngineRefs::New<Tint::Entries>();
			if (!tints) {
				return nullptr;
			}
			for (const auto& t : a_face.tints) {
				const auto templ = FindTemplate(race, a_face.female, t.templateId);
				if (!templ) {
					// A template from a mod our game lacks (a makeup mod only they have): left out, and said when it draws.
					if (t.value > 0 && tintsUnknown++ < 10) {
						REX::WARN("Face: a friend's tint layer names template {} (strength {}), which our race does not have (a mod they have and we lack?); left out", t.templateId, t.value);
					}
					continue;
				}
				if (const auto kind = ClassOf(templ); !FaceHeads::TintFits(t.type, kind)) {
					// Its class isn't the template's (another mod's race here, a bad client): made on it, the head build
					// would read the template as the wrong class.
					if (tintsMisfit++ < 10) {
						REX::WARN("Face: a friend's tint layer of class {} names template {}, which is of class {} here; left out", t.type, t.templateId,
							static_cast<int>(kind));
					}
					continue;
				}
				if (const auto entry = MakeTint(t, templ)) {
					tints->entriesA.push_back(entry);
				}
			}
			tintCount = tints->entriesA.size();
			npc->tintingData = tints;
		}

		if (a_parts & kBodyTint) {
			npc->bodyTintColorR = static_cast<std::int8_t>(a_face.bodyTint[0]);
			npc->bodyTintColorG = static_cast<std::int8_t>(a_face.bodyTint[1]);
			npc->bodyTintColorB = static_cast<std::int8_t>(a_face.bodyTint[2]);
			npc->bodyTintColorA = static_cast<std::int8_t>(a_face.bodyTint[3]);
		}
		// Its own face, not the base's: a settler's look comes from a template (faceNPC and the "use traits" template
		// flag), whose FaceGen files the engine loads as the head; with those left in place the copy's own head parts,
		// sculpting and tints are never looked at. Without them the copy is a runtime form with no files of its own:
		// told it has no prebuilt head (it is in copies), the engine builds its head from these as it loads, as it does
		// the player's (FaceWatch.h still watches for a head that does not come).
		if (a_parts & kHeadParts) {
			npc->faceNPC = nullptr;
			npc->actorData.templateUseFlags.reset(RE::ACTOR_BASE_DATA::TEMPLATE_USE_FLAG::kTraits);
		}
		++made;
		REX::INFO("Face: made base {:08X} from {:08X} with parts {:02X}: {} head parts, {} sliders, {} morphs, {} bones, {} tints{}{}{}{}", npc->GetFormID(), a_base->GetFormID(), a_parts,
			(a_parts & kHeadParts) ? headParts.size() : 0, sliderCount, (a_parts & kSliders) ? a_face.morphs.size() : 0,
			(a_parts & kBones) ? a_face.bones.size() : 0, tintCount, skin ? std::format(", skin {:08X}", a_face.skin) : std::string{},
			OwnHead(a_parts) ? " (its own head)" : " (the settler's head)", strength,
			outfit ? std::format(", without the settler's outfit {:08X}", outfit->GetFormID()) : std::string{});
		return npc;
	}

	bool HasHead(RE::TESObjectREFR* a_actor)
	{
		return a_actor && a_actor->Get3D() && a_actor->GetFaceNodeSkinned() != nullptr;
	}

	void Rebuild(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return;
		}
		++rebuilds;
		// Everything built again, head included (LooksMenu asks the same after editing an NPC's face), now, from our frame: not
		// queued. Queued, it ran in the engine's task drain (+BD7240 -> +C35690), which removes all its parts (+CA2550 ->
		// +358900) after letting go of the scene walk's references to its nodes and before waiting for that walk: a part
		// freed under the walk. Our frame runs after the drain's wait. The parts' detaching is still queued from here (+358AB0 ->
		// +C45C00, task 0x2E) and runs in the next drain: whoever asks holds the tree through it (Drop3D::Note, HeldTree.h).
		// The engine trace's mark (when it records): extra 1 = built at once from our frame, not queued.
		Trace::Mark(Trace::MarkId::kReset3DQueued, a_actor->GetFormID(), 1);
		a_actor->Reset3D(true, 0, false, 0);
	}

	void Built(std::uint32_t a_playerId, std::uint32_t a_actorId)
	{
		++built;
		REX::INFO("Face: player {}'s stand-in {:08X} has its own head, built by the engine ({} times told a copy builds its head)", a_playerId, a_actorId, toldNo.load(std::memory_order_relaxed));
	}

	void GaveUp(std::uint32_t a_playerId, bool a_ours)
	{
		if (a_ours) {
			++gaveUpOurs;
			REX::WARN("Face: player {}'s stand-in took our own player's head while loaded; placed again with the settler's face, and their own head not shown again this session", a_playerId);
		} else {
			++gaveUpNoHead;
			REX::WARN("Face: the engine built no head for player {}'s stand-in with their own head parts (not after a rebuild either); placed again with the settler's face, and their own head not shown again this session", a_playerId);
		}
	}

	void RepairOurs()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		++repairs;
		REX::WARN("Face: our own player's head is still gone after the stand-in that took it went; asked the engine for it back");
		constexpr auto head = static_cast<std::uint32_t>(std::to_underlying(RE::RESET_3D_FLAGS::kHead) | std::to_underlying(RE::RESET_3D_FLAGS::kFace));
		Trace::Mark(Trace::MarkId::kReset3DQueued, player->GetFormID());
		player->Reset3D(false, head, true, 0);
	}

	std::string Describe()
	{
		return std::format("faces: parts={:02X} patched={} copies={} told={} made={} rejected={} built={} rebuilds={} gaveup={}/{} repairs={} full={} strengths={}", Parts(), patched,
			copies.Size(), toldNo.load(std::memory_order_relaxed), made, rejected, built, rebuilds, gaveUpNoHead, gaveUpOurs, repairs, full, strengths);
	}
}
