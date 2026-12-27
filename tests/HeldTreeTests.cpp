// The nodes of a stand-in's 3D held through the engine's task drain (game/HeldTree.h), and when they are (DeferredDelete::HoldTree):
// the engine's order is played as read from the game (1.11.240): a part taken off is detached and let go of by a queued task,
// which runs while the scene walk may still have the part's address.

#include "Test.h"

#include "game/DeferredDelete.h"
#include "game/HeldTree.h"

#include <chrono>
#include <functional>
#include <memory>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	struct Node
	{
		std::vector<std::shared_ptr<Node>> children;
	};
	using Pointer = std::shared_ptr<Node>;

	void Children(Node& a_node, const std::function<void(const Pointer&)>& a_visit)
	{
		for (const auto& child : a_node.children) {
			a_visit(child);
		}
	}

	Pointer Add(const Pointer& a_parent)
	{
		return a_parent->children.emplace_back(std::make_shared<Node>());
	}

	// The engine's queue: a part taken off is held by its task, and detached and let go of as the queue drains.
	struct Engine
	{
		std::vector<std::pair<Pointer, Pointer>> queue;  // parent, part

		void TakeOff(const Pointer& a_parent, const Pointer& a_part) { queue.emplace_back(a_parent, a_part); }
		void Drain()
		{
			for (auto& [parent, part] : queue) {
				std::erase(parent->children, part);
			}
			queue.clear();
		}
	};

	constexpr std::uint32_t FRAMES = 2;
}

TEST("held tree: a part the engine's drain takes off outlives the walk that may still read it, and what is under it too")
{
	Engine                  engine;
	HeldTree::Book<Pointer> book;
	const auto              root = std::make_shared<Node>();
	std::weak_ptr<Node>     part, under;
	{
		const auto body = Add(Add(root));
		part = body;
		under = Add(body);
		book.Hold(root, Children);
		engine.TakeOff(root->children[0], body);  // our frame: an unequip or a rebuild, only queued
	}
	engine.Drain();  // the walk still has the part's address here
	CHECK(root->children[0]->children.empty());
	CHECK(!part.expired());
	CHECK(!under.expired());
	book.Frame(FRAMES);
	CHECK(!part.expired());
	book.Frame(FRAMES);  // the engine's wait for the walk is past: let go of
	CHECK(part.expired());
	CHECK(under.expired());
	CHECK(book.Size() == 0u);
}

TEST("held tree: a part put on later is held once the tree is held again, and holding again starts the time again")
{
	Engine                  engine;
	HeldTree::Book<Pointer> book;
	const auto              root = std::make_shared<Node>();
	book.Hold(root, Children);
	book.Frame(FRAMES);
	std::weak_ptr<Node> part = Add(root);
	book.Hold(root, Children);
	CHECK(book.Size() == 2u);
	engine.TakeOff(root, part.lock());
	engine.Drain();
	book.Frame(FRAMES);
	CHECK(!part.expired());
	CHECK(book.Size() == 2u);  // the root's time started again
	book.Frame(FRAMES);
	CHECK(part.expired());
	CHECK(book.Most() == 2u);
}

TEST("held tree: nothing is held of no 3D, and a tree past the limit is held up to it and counted")
{
	HeldTree::Book<Pointer> book;
	book.Hold(nullptr, Children);
	CHECK(book.Size() == 0u);
	const auto root = std::make_shared<Node>();
	for (std::size_t i = 1; i < HeldTree::MOST; ++i) {
		Add(root);
	}
	book.Hold(root, Children);
	CHECK(book.Size() == HeldTree::MOST);
	CHECK(book.Capped() == 0u);
	Add(root);
	book.Hold(root, Children);
	CHECK(book.Size() <= HeldTree::MOST + 1);
	CHECK(book.Capped() == 1u);
}

TEST("deferred delete: a stand-in's tree is held while a rebuild or gear work of ours can still take parts off it, and no longer")
{
	const DeferredDelete::Root::Clock::time_point r0{ 100s };
	DeferredDelete::Root                          root;
	DeferredDelete::See(root, 0x1000, r0);
	CHECK(!DeferredDelete::HoldTree(root, r0));
	// gear: its pieces load and swap over the next seconds
	DeferredDelete::GearChanged(root, r0);
	CHECK(DeferredDelete::HoldTree(root, r0));
	CHECK(DeferredDelete::HoldTree(root, r0 + DeferredDelete::GEAR_QUIET - 1ms));
	CHECK(!DeferredDelete::HoldTree(root, r0 + DeferredDelete::GEAR_QUIET));
	// a rebuild: until it is no longer watched for
	DeferredDelete::AskedRebuild(root, 0x1000, r0 + 10s);
	CHECK(DeferredDelete::HoldTree(root, r0 + 10s));
	CHECK(DeferredDelete::HoldTree(root, r0 + 10s + DeferredDelete::STALE - 1ms));
	CHECK(!DeferredDelete::HoldTree(root, r0 + 10s + DeferredDelete::STALE));
	// no 3D: nothing to hold
	DeferredDelete::Root none;
	DeferredDelete::GearChanged(none, r0);
	CHECK(!DeferredDelete::HoldTree(none, r0));
}
