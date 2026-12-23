// c++ -std=c++20 -Irecomp/cloud recomp/cloud/CloudSaves.cpp recomp/tests/cloud_saves.cpp -o t && ./t
#include "CloudSaves.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unistd.h>
namespace fs = std::filesystem;
static fs::path root;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static void put(const fs::path &p, const std::string &text) { fs::create_directories(p.parent_path()); std::ofstream(p) << text; }
static std::string get(const fs::path &p) { std::ifstream in(p); std::stringstream s; s << in.rdbuf(); return s.str(); }
static int count(const fs::path &dir) { int n = 0; for (auto &e : fs::directory_iterator(dir)) n += e.path().extension() == ".RA3Campaign"; return n; }

struct Device {
	fs::path save;
	CloudSaveSync sync;
	explicit Device(const char *name) : save(root / name / "Save"), sync(save, root / "cloud", root / name / "state", CloudSaves_Prefix("G")) { fs::create_directories(save); }
};
static void fresh() { fs::remove_all(root); fs::create_directories(root); }

int main()
{
	char dir[] = "/tmp/cloudsavesXXXXXX";
	root = mkdtemp(dir);

	{ fresh(); Device a("a"), b("b");                       // new save travels, then an update
	  put(a.save / "Game 0.RA3Campaign", "one"); a.sync.sync(true); b.sync.sync(true);
	  CHECK(get(b.save / "Game 0.RA3Campaign") == "one");
	  put(b.save / "Game 0.RA3Campaign", "one, further"); b.sync.sync(true); a.sync.sync(true);
	  CHECK(get(a.save / "Game 0.RA3Campaign") == "one, further"); CHECK(count(a.save) == 1);
	  CHECK(a.sync.sync(true) == 0 && b.sync.sync(true) == 0); }

	{ fresh(); Device a("a"), b("b");                       // same name, different saves: keep both
	  put(a.save / "Game 0.RA3Campaign", "ipad"); put(b.save / "Game 0.RA3Campaign", "mac");
	  a.sync.sync(true); b.sync.sync(true); a.sync.sync(true);
	  CHECK(count(a.save) == 2 && count(b.save) == 2);
	  CHECK(get(a.save / "Game 0.RA3Campaign") == "ipad" && get(a.save / "Game 0 (2).RA3Campaign") == "mac");
	  CHECK(get(b.save / "Game 0 (2).RA3Campaign") == "mac"); }

	{ fresh(); Device a("a"), b("b");                       // both changed a synced save
	  put(a.save / "Game 0.RA3Campaign", "start"); a.sync.sync(true); b.sync.sync(true);
	  put(a.save / "Game 0.RA3Campaign", "a went on"); put(b.save / "Game 0.RA3Campaign", "b went on too");
	  a.sync.sync(true); b.sync.sync(true); a.sync.sync(true);
	  CHECK(count(a.save) == 2 && count(b.save) == 2); }

	{ fresh(); Device a("a"), b("b");                       // a deletion travels
	  put(a.save / "Game 0.RA3Campaign", "old"); a.sync.sync(true); b.sync.sync(true);
	  fs::remove(a.save / "Game 0.RA3Campaign"); a.sync.sync(true); b.sync.sync(true); a.sync.sync(true);
	  CHECK(count(a.save) == 0 && count(b.save) == 0 && count(root / "cloud") == 0);
	  put(a.save / "Game 0.RA3Campaign", "new"); a.sync.sync(true); b.sync.sync(true);
	  CHECK(get(b.save / "Game 0.RA3Campaign") == "new"); }

	{ fresh(); Device a("a"), b("b");                       // the record arrives late, after a re-upload
	  put(a.save / "Game 0.RA3Campaign", "old"); a.sync.sync(true); b.sync.sync(true);
	  fs::remove(a.save / "Game 0.RA3Campaign"); a.sync.sync(true);
	  fs::path mark; for (auto &e : fs::directory_iterator(root / "cloud")) if (e.path().extension() == ".deleted") mark = e.path();
	  CHECK(!mark.empty()); fs::rename(mark, root / "held"); b.sync.sync(true);
	  CHECK(count(root / "cloud") == 1); fs::rename(root / "held", mark);
	  a.sync.sync(true); b.sync.sync(true); a.sync.sync(true); b.sync.sync(true);
	  CHECK(count(a.save) == 0 && count(b.save) == 0 && count(root / "cloud") == 0);
	  put(a.save / "Game 0.RA3Campaign", "old"); a.sync.sync(true); b.sync.sync(true); // player puts it back
	  CHECK(count(a.save) == 1 && get(b.save / "Game 0.RA3Campaign") == "old"); }

	{ fresh(); Device a("a");                               // another profile's saves are not touched
	  put(root / "cloud" / "G B~Game 0.RA3Campaign", "zh"); a.sync.sync(true);
	  CHECK(count(a.save) == 0 && count(root / "cloud") == 1);
	  for (auto &e : fs::directory_iterator(root / "cloud")) CHECK(!e.is_directory()); }

	{ fresh(); Device a("a"), b("b");                       // deleted here, played on there: keep it
	  put(a.save / "Game 0.RA3Campaign", "old"); a.sync.sync(true); b.sync.sync(true);
	  put(b.save / "Game 0.RA3Campaign", "played on"); b.sync.sync(true);
	  fs::remove(a.save / "Game 0.RA3Campaign"); a.sync.sync(true);
	  CHECK(get(a.save / "Game 0.RA3Campaign") == "played on"); }

	{ fresh(); Device a("a");                               // empty cloud (other account) deletes nothing
	  put(a.save / "Game 0.RA3Campaign", "mine"); a.sync.sync(true);
	  fs::remove_all(root / "cloud"); a.sync.sync(true);
	  CHECK(count(a.save) == 1 && count(root / "cloud") == 1); }

	{ fresh(); { Device a("a"); put(a.save / "Game 0.RA3Campaign", "mine"); a.sync.sync(true); }
	  fs::remove_all(root / "a" / "Save");                    // reset install gets its saves back
	  CloudSaveSync again(root / "a" / "Save", root / "cloud", root / "a" / "state", CloudSaves_Prefix("G")); again.sync(true);
	  CHECK(get(root / "a" / "Save" / "Game 0.RA3Campaign") == "mine" && count(root / "cloud") == 1); }

	{ fresh(); Device a("a"), b("b");                       // not downloaded yet: wait, change nothing
	  put(a.save / "Game 0.RA3Campaign", "ipad"); a.sync.sync(true);
	  put(b.save / "Game 0.RA3Campaign", "mac"); b.sync.isReady = [](const fs::path &) { return false; };
	  CHECK(b.sync.sync(true) == 0 && get(b.save / "Game 0.RA3Campaign") == "mac");
	  put(b.save / "Game 5.RA3Campaign", "fresh"); CHECK(b.sync.sync(false) == 0); // still settling
	  put(root / "cloud" / ".G~Game 7.RA3Campaign.icloud", "x"); fs::remove(b.save / "Game 5.RA3Campaign");
	  put(b.save / "Game 7.RA3Campaign", "local seven"); CHECK(b.sync.sync(true) == 0); }

	CHECK(CloudSaves_IsSave("Soviet Campaign Autosave.RA3Autosave") && CloudSaves_IsSave("a.ra3skirmish") && CloudSaves_IsSave("a.RA3CampaignMP"));
	CHECK(!CloudSaves_IsSave("camp_s01.map") && !CloudSaves_IsSave("._a.RA3Campaign") && !CloudSaves_IsSave(".RA3Campaign"));
	CHECK(CloudSaves_Prefix("a~b") != CloudSaves_Prefix("a") + "b~" && CloudSaves_Prefix("a~b").find("a~") != 0);

	fs::remove_all(root);
	printf(failures ? "%d failed\n" : "all cloud save tests passed\n", failures);
	return failures != 0;
}
