// Crash cuts use disposable Linux files and _exit, never device storage.
#include "stock_sequence_store.h"
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sys/wait.h>

using proof::Store;
namespace fs = std::filesystem;
using Image = std::array<unsigned char, 1024>;

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "storage check failed on line %d\n", __LINE__); std::abort(); } } while (0)

static Image fixture(unsigned seed) {
    Image value;
    for (size_t i = 0; i < value.size(); ++i) value[i] = (seed + 17 * i) % 251;
    return value;
}

static void expect(const std::string& dir, const std::string& key, Store::Outcome status,
                   const Image& value = {}) {
    Store reopened(dir);
    auto buffer = fixture(71);
    CHECK(reopened.read(key, buffer.data(), buffer.size()) == status);
    CHECK(buffer == (status == Store::ok ? value : fixture(71)));
}

enum Operation { pin, update, remove_pin };

static void cut(const std::string& dir, Operation op, Store::Point at, const Image& value) {
    pid_t worker = ::fork();
    CHECK(worker >= 0);
    if (!worker) {
        Store opened(dir);
        opened.hook = [at](Store::Point reached) {
            if (reached == at) ::_exit(73);
        };
        if (op == pin) opened.create("dF", value.data(), value.size());
        if (op == update) opened.replace("working", value.data(), value.size());
        if (op == remove_pin) opened.erase("dF");
        ::_exit(74); // missed the intended interruption
    }
    int status = 0;
    pid_t result;
    do { result = ::waitpid(worker, &status, 0); } while (result < 0 && errno == EINTR);
    CHECK(result == worker && WIFEXITED(status) && WEXITSTATUS(status) == 73);
}

int main() {
    auto path = (fs::temp_directory_path() / "sequence-storage-XXXXXX").string();
    CHECK(::mkdtemp(path.data()));
    const auto original = fixture(1), edited = fixture(2), other = fixture(3);
    {
        Store store(path);
        CHECK(store.create("sP", other.data(), other.size()) == Store::ok);
        for (auto at : {Store::written, Store::synced, Store::published, Store::durable}) {
            bool visible = at == Store::published || at == Store::durable;
            cut(path, pin, at, original);
            expect(path, "dF", visible ? Store::ok : Store::absent, original);
            if (!visible) CHECK(store.create("dF", original.data(), original.size()) == Store::ok);
            CHECK(store.replace("working", original.data(), original.size()) == Store::ok);
            cut(path, update, at, edited);
            expect(path, "working", Store::ok, visible ? edited : original);
            expect(path, "dF", Store::ok, original);
            expect(path, "sP", Store::ok, other);
            if (visible) cut(path, remove_pin, at, original);
            else CHECK(store.erase("dF") == Store::ok);
            expect(path, "dF", Store::absent);
            expect(path, "sP", Store::ok, other);
        }
        CHECK(store.create("dF", original.data(), original.size()) == Store::ok);
        for (unsigned roll = 1; roll <= 10; ++roll) {
            auto candidate = fixture(100 + roll);
            CHECK(store.create("dF", candidate.data(), candidate.size()) == Store::failed);
            CHECK(store.replace("working", candidate.data(), candidate.size()) == Store::ok);
            expect(path, "dF", Store::ok, original);
            expect(path, "working", Store::ok, candidate);
        }
        auto wrong = fixture(21);
        CHECK(store.read("dF", wrong.data(), wrong.size() - 1) == Store::corrupt && wrong == fixture(21));
        CHECK(store.erase("../sP") == Store::failed);
        const fs::path working = fs::path(path) / "working";
        {
            std::fstream file(working, std::ios::binary | std::ios::in | std::ios::out);
            file.seekp(-1, std::ios::end);
            file.put(static_cast<char>(255));
            CHECK(file.good());
        }
        expect(path, "working", Store::corrupt);
        fs::resize_file(working, 7);
        expect(path, "working", Store::corrupt);
        fs::copy_file(fs::path(path) / "dF", working, fs::copy_options::overwrite_existing);
        expect(path, "working", Store::corrupt);
        expect(path, "dF", Store::ok, original);
        expect(path, "sP", Store::ok, other);
    }
    fs::remove_all(path);
    std::puts("storage passed: 10 process exits, 10 protected rolls, corrupt and partial records refused");
}
