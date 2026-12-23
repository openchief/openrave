// FavoritesData: what a favourite keeps, and reading the saved list back.
#include "FavoritesData.h"

#include <cstdio>

static int failures = 0;
static void expect(bool ok, const char *what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

int main()
{
    using namespace FavoritesData;
    const QVariantMap movie{{"title", "Heat"}, {"backdrop_path", "/a.jpg"}, {"vote_average", 7.9}, {"cast", QVariantList{1, 2}},
                            {"overview", ""}};
    const QVariantMap e = entry("movie", "949", movie, 5);
    expect(e.value("kind") == "movie" && e.value("id") == "949" && e.value("added").toLongLong() == 5, "kind, id and time kept");
    expect(e.value("title") == "Heat" && e.value("backdrop_path") == "/a.jpg" && e.value("vote_average").toDouble() == 7.9,
           "the shown fields kept");
    expect(!e.contains("cast") && !e.contains("overview"), "other fields and empty text dropped");

    const QVariantMap ch = entry("channel", "CGTN.cn", {{"name", "CGTN"}, {"countryName", "China"}, {"title", "x"}}, 1);
    expect(ch.value("name") == "CGTN" && ch.value("countryName") == "China" && !ch.contains("title"), "a channel keeps its own fields");

    expect(entry("book", "1", {}, 0).isEmpty(), "unknown kind refused");
    expect(entry("movie", "12a", {}, 0).isEmpty(), "a TMDB id is digits");
    expect(entry("channel", "../etc", {}, 0).isEmpty(), "a channel id can't hold a path");
    expect(entry("channel", "", {}, 0).isEmpty(), "an empty id refused");

    const QVariantList list{entry("tv", "1399", {{"name", "GoT"}}, 3), entry("channel", "CGTN.cn", {{"name", "CGTN"}}, 2)};
    const QVariantList back = read(write(list));
    expect(back.size() == 2 && back[0].toMap().value("name") == "GoT" && back[1].toMap().value("id") == "CGTN.cn",
           "written and read back, in order");

    const QByteArray messy = R"([{"kind":"tv","id":"1","name":"A"},{"kind":"tv","id":"1","name":"B"},
        {"kind":"x","id":"2"},{"id":"3"},"text",{"kind":"movie","id":"4","title":{"nested":1}}])";
    const QVariantList got = read(messy);
    expect(got.size() == 2, "bad entries and repeats dropped");
    expect(got.value(0).toMap().value("name") == "A", "the first of a repeat stays");
    expect(!got.value(1).toMap().contains("title"), "a field that isn't text or a number is dropped");
    expect(read("not json").isEmpty(), "a broken file reads as empty");

    if (failures == 0)
        std::printf("favorites: ok\n");
    return failures == 0 ? 0 : 1;
}
