#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

// The nodes of a stand-in's 3D held through the engine's next task drain (Drop3D::Hold), game-free (tests/HeldTreeTests.cpp).
// A worn part the engine takes off (+358AB0, ID 2194342, for an unequip, a rebuild or a dropped 3D) is not detached there and
// then, even when asked from our frame: +C45C00 (2229191) queues task 0x2E, which takes one reference on the part. The task
// runs in the drain (+BD7240, 2227626), detaches the part (+3589B0, 2194341) and lets go of it: the last reference, so the
// part is freed while the scene walk (+4C1A30 -> +4E5E70) may still read it from its parent's children. The root held alone
// does not keep it: by then the part is not under the root any more. So every node of the tree is held.
namespace HeldTree
{
	// Nodes held at most for one tree. A stand-in's has 67 to 69, one in power armor more; past it the rest is not held (counted).
	inline constexpr std::size_t MOST = 1024;

	// Pointer: a counted pointer to a node (the game's NiPointer), get() its address.
	template <class Pointer>
	class Book
	{
	public:
		// a_root and all under it, held until Frame has let go of it; one held already starts again from this frame. a_children:
		// (node, visit) calls visit(child) for each child of the node, none null.
		template <class Children>
		void Hold(const Pointer& a_root, Children&& a_children)
		{
			if (!a_root) {
				return;
			}
			stack.clear();
			stack.push_back(a_root);
			std::size_t count = 0;
			while (!stack.empty()) {
				if (count == MOST) {
					++capped;
					break;
				}
				const Pointer node = std::move(stack.back());
				stack.pop_back();
				++count;
				held.insert_or_assign(node.get(), Entry{ node, frames });
				a_children(*node, [&](const Pointer& a_child) { stack.push_back(a_child); });
			}
			stack.clear();
			most = (std::max)(most, held.size());
		}

		// Once a frame of ours: lets go of what was held a_frames frames ago.
		void Frame(std::uint32_t a_frames)
		{
			++frames;
			std::erase_if(held, [&](const auto& a_held) { return a_held.second.frame + a_frames <= frames; });
		}

		[[nodiscard]] std::size_t   Size() const { return held.size(); }
		[[nodiscard]] std::size_t   Most() const { return most; }
		[[nodiscard]] std::uint32_t Capped() const { return capped; }

	private:
		struct Entry
		{
			Pointer       node;
			std::uint64_t frame = 0;
		};

		std::unordered_map<const void*, Entry> held;
		std::vector<Pointer>                   stack;
		std::uint64_t                          frames = 0;
		std::size_t                            most = 0;
		std::uint32_t                          capped = 0;
	};
}
