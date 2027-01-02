// Señal por guion (senales_externas.md §6b) y señal manual (§6a).

// C++ INCLUDES
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <thread>

// PROJECT INCLUDES
#include "support.hpp"

using namespace ms_test;

namespace
{

/// Fichero temporal que se borra al salir.
class TempFile
{
public:
    explicit TempFile(const std::string& content)
    {
        static int n = 0;
        path_ = std::filesystem::temp_directory_path() / ("degoras_mount_signal_test_" + std::to_string(++n) + ".txt");
        std::ofstream(path_, std::ios::binary) << content;
    }
    ~TempFile()
    {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

constexpr const char* kUtcScript =
    "# señal, hora UTC, valor\n"
    "mount, 2026-10-28T19:18:01.000Z, active\n"
    "mount, 2026-10-28T19:18:03.000Z, inactive\n"
    "# corte del enlace desde la hora indicada\n"
    "mount, 2026-10-28T19:18:10.000Z, link_down\n"
    "mount, 2026-10-28T19:18:12.500Z, link_up\n"
    "laser_firing, 2026-10-28T19:18:05.000Z, active\n";

void test_utc_script()
{
    TempFile f(kUtcScript);
    auto m = make_scripted_mount(f.path());
    auto read = [&](long long ms, long long u = 0) { return m->read(frame(ms, u), 0); };
    CHECK(!is_active(read(500)));
    CHECK(is_active(read(1000)));
    CHECK(is_active(read(2999)));
    CHECK(!is_active(read(3000)));
    CHECK(is_active(read(700, 300)));         // la ventana toca el inicio de Active
    CHECK(!is_active(read(5000)));            // los eventos del láser no afectan a la montura
    // Corte desde 10 s: hasta 1 s se conserva el último valor (Inactive) sin marcar; después, link_lost.
    MountReading r = read(10500);
    CHECK(r.status == tr::MountSignalStatus::Inactive && !r.link_lost);
    CHECK(!read(11000).link_lost);            // exactamente el timeout: no lo supera
    r = read(11001);
    CHECK(r.status == tr::MountSignalStatus::Inactive && r.link_lost);
    CHECK(read(12499).link_lost);
    CHECK(!read(12500).link_lost);            // link_up
    // Sin hora: repite la lectura anterior con hora (SUPUESTO) y no lanza.
    CHECK(m->read(no_time(), 0).status == tr::MountSignalStatus::Inactive);
    CHECK(m->warnings().empty());
}

void test_utc_script_link_down_while_active()
{
    TempFile f("mount, 2026-10-28T19:18:00.000Z, active\n"
               "mount, 2026-10-28T19:18:02.000Z, link_down\n");
    auto m = make_scripted_mount(f.path());
    CHECK(is_active(m->read(frame(2500), 0)));          // dentro del timeout: se conserva Active
    CHECK(!m->read(frame(2500), 0).link_lost);
    const MountReading r = m->read(frame(3500), 0);     // fuera: Inactive + link_lost (fila 21 de estados.md)
    CHECK(r.status == tr::MountSignalStatus::Inactive && r.link_lost);
}

void test_frame_script()
{
    TempFile f("# señal, índice de fotograma, valor\n"
               "mount, frame:180, active\n"
               "mount, frame:205, inactive\n"
               "mount, frame:300, link_down\n"
               "mount, frame:310, link_up\n");
    auto m = make_scripted_mount(f.path());
    CHECK(!is_active(m->read(no_time(), 179)));
    CHECK(is_active(m->read(no_time(), 180)));
    CHECK(is_active(m->read(no_time(), 204)));
    CHECK(!is_active(m->read(no_time(), 205)));
    // Por índice no hay hora con que medir: el corte es inmediato (SUPUESTO).
    CHECK(!m->read(no_time(), 299).link_lost);
    CHECK(m->read(no_time(), 300).link_lost);
    CHECK(m->read(no_time(), 309).link_lost);
    CHECK(!m->read(no_time(), 310).link_lost);
    // La hora del fotograma se ignora en este modo.
    CHECK(is_active(m->read(frame(0), 190)));
}

void test_deterministic()
{
    TempFile f(kUtcScript);
    auto a = make_scripted_mount(f.path());
    auto b = make_scripted_mount(f.path());
    for (long long ms = 0; ms < 14000; ms += 37)
    {
        const MountReading ra = a->read(frame(ms, 120), 0), rb = b->read(frame(ms, 120), 0);
        CHECK(ra.status == rb.status && ra.link_lost == rb.link_lost);
    }
}

void test_script_errors_do_not_throw()
{
    {   // Fichero que no existe.
        auto m = make_scripted_mount(std::filesystem::path("no/existe/eventos.txt"));
        CHECK(m != nullptr);
        CHECK(m->read(frame(0), 0).status == tr::MountSignalStatus::NotConfigured);
        CHECK(!m->warnings().empty());
    }
    {   // Mezcla de horas e índices: se rechaza entero.
        TempFile f("mount, 2026-10-28T19:18:01.000Z, active\nmount, frame:5, inactive\n");
        auto m = make_scripted_mount(f.path());
        CHECK(m->read(frame(1000), 5).status == tr::MountSignalStatus::NotConfigured);
        CHECK(!m->warnings().empty());
    }
    {   // Líneas malas: se ignoran con aviso y el resto vale.
        TempFile f("mount, 2026-10-28T19:18:01.000Z, active\n"
                   "mount, esto no es una hora, active\n"
                   "mount, 2026-13-45T25:00:00Z, active\n"
                   "mount, 2026-10-28T19:18:02.000Z, explotar\n"
                   "otra, 2026-10-28T19:18:02.000Z, active\n"
                   "solo dos campos, active\n"
                   "mount, 2026-10-28T19:18:03.000Z, inactive   \r\n");
        auto m = make_scripted_mount(f.path());
        CHECK(is_active(m->read(frame(1500), 0)));
        CHECK(!is_active(m->read(frame(3500), 0)));
        CHECK(m->warnings().size() == 5);
    }
    {   // Fichero vacío y de otra señal: Inactive con aviso.
        TempFile f("laser_firing, 2026-10-28T19:18:05.000Z, active\n");
        auto m = make_scripted_mount(f.path());
        CHECK(m->read(frame(6000), 0).status == tr::MountSignalStatus::Inactive);
        CHECK(!m->warnings().empty());
    }
    {   // Desordenado: se ordena con aviso.
        TempFile f("mount, 2026-10-28T19:18:03.000Z, inactive\nmount, 2026-10-28T19:18:01.000Z, active\n");
        auto m = make_scripted_mount(f.path());
        CHECK(is_active(m->read(frame(2000), 0)));
        CHECK(!m->warnings().empty());
    }
}

/// Punto 3a: una coma final no pasa por buena; la línea se descarta con aviso.
void test_trailing_comma()
{
    TempFile f("mount, frame:10, active,\nmount, frame:20, active\n");
    auto m = make_scripted_mount(f.path());
    CHECK(!is_active(m->read(no_time(), 15)));   // la línea de la coma final no creó el evento del fotograma 10
    CHECK(is_active(m->read(no_time(), 20)));
    const auto w = m->warnings();
    CHECK(w.size() == 1 && w[0].find("línea 1") != std::string::npos && w[0].find("coma final") != std::string::npos);
}

/// Punto 3b: dos link_down seguidos sin link_up no reinician el instante del corte.
void test_repeated_link_down()
{
    TempFile f("mount, 2026-10-28T19:18:10.000Z, link_down\nmount, 2026-10-28T19:18:12.000Z, link_down\n"
               "mount, 2026-10-28T19:18:14.000Z, link_up\n");
    auto m = make_scripted_mount(f.path());
    CHECK(!m->read(frame(10500), 0).link_lost);   // aún dentro del timeout de 1 s desde las 19:18:10
    CHECK(m->read(frame(11500), 0).link_lost);
    // Con el segundo link_down (19:18:12) el corte lleva 0,5 s desde él, pero 2,5 s desde el primero: sigue perdido.
    CHECK(m->read(frame(12500), 0).link_lost);
    CHECK(m->read(frame(13999), 0).link_lost);
    CHECK(!m->read(frame(14000), 0).link_lost);   // link_up
    // Un link_up intermedio sí reinicia: nuevo corte, nuevo instante.
    TempFile g("mount, frame:1, link_down\nmount, frame:2, link_up\nmount, frame:3, link_down\n");
    auto n = make_scripted_mount(g.path());
    CHECK(n->read(no_time(), 1).link_lost && !n->read(no_time(), 2).link_lost && n->read(no_time(), 3).link_lost);
}

/// Punto 3c: el índice se acota antes del static_cast (sin él, UINT64_MAX daría −1 y se perdería el evento).
void test_huge_index()
{
    TempFile f("mount, frame:5, active\n");
    auto m = make_scripted_mount(f.path());
    CHECK(is_active(m->read(no_time(), std::numeric_limits<std::uint64_t>::max())));
    CHECK(is_active(m->read(no_time(), static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + 1)));
}

/// make_scripted_mount_from_text (senales_externas.md §5): mismas reglas que con fichero. Se compara lectura a lectura
/// con la versión de fichero, por hora y por índice, y se repiten los casos de error.
void test_from_text()
{
    {   // Por hora UTC: mismas lecturas y mismos avisos que el fichero.
        TempFile f(kUtcScript);
        auto a = make_scripted_mount(f.path());
        auto b = make_scripted_mount_from_text(kUtcScript);
        CHECK(b != nullptr);
        for (long long ms = 0; ms < 14000; ms += 41)
        {
            const MountReading ra = a->read(frame(ms, 120), 0), rb = b->read(frame(ms, 120), 0);
            CHECK(ra.status == rb.status && ra.link_lost == rb.link_lost);
        }
        CHECK(a->warnings() == b->warnings());
    }
    {   // Por índice.
        const std::string text = "mount, frame:180, active\nmount, frame:205, inactive\n"
                                 "mount, frame:300, link_down\nmount, frame:310, link_up\n";
        auto m = make_scripted_mount_from_text(text);
        CHECK(!is_active(m->read(no_time(), 179)) && is_active(m->read(no_time(), 180)));
        CHECK(!is_active(m->read(no_time(), 205)));
        CHECK(m->read(no_time(), 300).link_lost && !m->read(no_time(), 310).link_lost);
    }
    {   // Errores: no lanzan y avisan, igual que con fichero.
        auto empty = make_scripted_mount_from_text("");
        CHECK(empty != nullptr);
        CHECK(empty->read(frame(0), 0).status == tr::MountSignalStatus::Inactive);
        CHECK(!empty->warnings().empty());
        auto mixed = make_scripted_mount_from_text("mount, 2026-10-28T19:18:01.000Z, active\nmount, frame:5, inactive\n");
        CHECK(mixed->read(frame(1000), 5).status == tr::MountSignalStatus::NotConfigured);
        CHECK(!mixed->warnings().empty());
        auto bad = make_scripted_mount_from_text("mount, frame:1, active,\nmount, frame:2, explotar\nmount, frame:3, active\r\n");
        CHECK(is_active(bad->read(no_time(), 3)));
        CHECK(bad->warnings().size() == 2);
        // Texto con bytes arbitrarios y sin salto de línea final.
        static constexpr char kJunk[] = "\0\xff,,,\n,,\nmount";
        auto junk = make_scripted_mount_from_text(std::string_view(kJunk, sizeof(kJunk) - 1));
        CHECK(junk != nullptr);
        CHECK(!junk->read(frame(0), 0).link_lost);
    }
    {   // La señal de láser sigue sin ser de la montura: un texto solo de laser_firing deja la montura Inactive.
        auto m = make_scripted_mount_from_text("laser_firing, frame:1, active\n");
        CHECK(m->read(no_time(), 1).status == tr::MountSignalStatus::Inactive);
    }
}

void test_laser_script()
{
    TempFile f(kUtcScript);
    auto l = make_scripted_laser(f.path());
    CHECK(l->read(frame(4000), 0) == tr::LaserFiringStatus::Inactive);
    CHECK(l->read(frame(5500), 0) == tr::LaserFiringStatus::Active);
    CHECK(l->read(frame(5500, 2000), 0) == tr::LaserFiringStatus::Active);
}

void test_manual()
{
    auto mm = make_manual_mount();
    CHECK(mm.signal && mm.control);
    MountReading r = mm.signal->read(no_time(), 0);
    CHECK(r.status == tr::MountSignalStatus::Inactive && !r.link_lost);   // configurada pero quieta
    mm.control->set_active(true);
    r = mm.signal->read(frame(0, 450), 0);                                // la hora no cuenta: regla 3
    CHECK(is_active(r) && !r.link_lost);
    mm.signal->reset();
    CHECK(!is_active(mm.signal->read(no_time(), 0)));
    auto ml = make_manual_laser();
    ml.control->set_active(true);
    CHECK(ml.signal->read(no_time(), 0) == tr::LaserFiringStatus::Active);
    // La señal puede entregarse a otro dueño y el control sigue valiendo (comparten vida).
    auto owner = std::move(mm.signal);
    mm.control->set_active(true);
    CHECK(is_active(owner->read(no_time(), 0)));
}

/// set_active desde otro hilo mientras otro llama a read(): sin carreras ni valores raros.
void test_manual_threads()
{
    auto mm = make_manual_mount();
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        for (int i = 0; !stop && i < 200000; ++i)
            mm.control->set_active(i % 2 == 0);
    });
    bool bad = false;
    for (int i = 0; i < 200000; ++i)
    {
        const MountReading r = mm.signal->read(no_time(), static_cast<std::uint64_t>(i));
        if (r.link_lost || r.status == tr::MountSignalStatus::NotConfigured)
            bad = true;
    }
    stop = true;
    writer.join();
    CHECK(!bad);
}

}   // namespace

int main()
{
    test_utc_script();
    test_utc_script_link_down_while_active();
    test_frame_script();
    test_deterministic();
    test_script_errors_do_not_throw();
    test_trailing_comma();
    test_repeated_link_down();
    test_huge_index();
    test_from_text();
    test_laser_script();
    test_manual();
    test_manual_threads();
    std::puts("UT_MountSignalScript: OK");
    return 0;
}
