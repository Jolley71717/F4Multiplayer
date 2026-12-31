#include "Test.h"

#include "net/JoinPassword.h"

// The password typed for a join by address: for that address only, and forgotten once the server says it is wrong, so the
// game's own tries again don't keep guessing with it (each wrong guess makes the address wait longer: common/JoinGuard.h).

TEST("join password: answers only the address it was typed for")
{
	JoinPassword typed;
	CHECK(typed.For("198.51.100.7").empty());
	typed.Set("hunter2", "198.51.100.7");
	CHECK(typed.For("198.51.100.7") == "hunter2");
	CHECK(typed.For("203.0.113.9").empty());
	CHECK(typed.For("").empty());
}

TEST("join password: a wrong one is forgotten, so the next try answers with nothing typed")
{
	JoinPassword typed;
	typed.Set("hunter3", "198.51.100.7");
	typed.Answered("198.51.100.7");
	typed.OnWrong();
	CHECK(typed.For("198.51.100.7").empty());
	// The right one typed next answers, and stays after a later refusal of something else.
	typed.Set("hunter2", "198.51.100.7");
	CHECK(typed.For("198.51.100.7") == "hunter2");
}

TEST("join password: one typed while a wrong answer was on its way is kept")
{
	JoinPassword typed;
	typed.Set("hunter3", "198.51.100.7");
	typed.Answered("198.51.100.7");
	typed.Set("hunter2", "198.51.100.7");  // typed before the refusal of hunter3 came
	typed.OnWrong();
	CHECK(typed.For("198.51.100.7") == "hunter2");
}

TEST("join password: nothing typed, a refusal forgets nothing later typed; a refusal with no answer out does nothing")
{
	JoinPassword typed;
	typed.Answered("198.51.100.7");  // answered with nothing typed
	typed.Set("hunter2", "198.51.100.7");
	typed.OnWrong();
	CHECK(typed.For("198.51.100.7") == "hunter2");
	typed.OnWrong();  // no answer out since
	CHECK(typed.For("198.51.100.7") == "hunter2");
}

TEST("join password: right after reconnects, it stays")
{
	JoinPassword typed;
	typed.Set("hunter2", "198.51.100.7");
	for (int i = 0; i < 3; ++i) {
		typed.Answered("198.51.100.7");  // let in each time: no refusal
		CHECK(typed.For("198.51.100.7") == "hunter2");
	}
}

TEST("join password: a server that never asked for it has it forgotten, another address's stays")
{
	JoinPassword typed;
	typed.Set("hunter2", "198.51.100.7");
	typed.NotAsked("203.0.113.9");
	CHECK(typed.For("198.51.100.7") == "hunter2");
	typed.NotAsked("198.51.100.7");
	CHECK(typed.For("198.51.100.7").empty());
}
