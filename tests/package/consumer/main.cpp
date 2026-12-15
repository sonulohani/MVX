// An application that only has the installed package: headers, import libraries and the exported targets.
#include <cstdio>

#include <mvx/core/Version.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/geometry/TriangleMesh.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/medical/Measurements.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/scene/Scene.hpp>

int main()
{
    if (!mvx::runtimeMatchesHeaders()) {
        std::fprintf(stderr, "loaded MVX %d.%d.%d does not match the headers %d.%d.%d\n", mvx::runtimeVersion().major,
                     mvx::runtimeVersion().minor, mvx::runtimeVersion().patch, mvx::headerVersion.major,
                     mvx::headerVersion.minor, mvx::headerVersion.patch);
        return 1;
    }

    mvx::MeshLibrary library;
    auto mesh = library.add(mvx::primitives::makeBox({1, 2, 3}));
    if (!mesh)
        return 2;

    mvx::Scene scene;
    const mvx::Entity e = scene.createEntity("box");
    scene.addComponent<mvx::MeshComponent>(e, mvx::MeshComponent{mesh.value()});
    scene.setLocalTransform(e, mvx::Transform::fromTranslation({1, 0, 0}));
    if (scene.getWorldTransform(e).at(0, 3) != 1.0)
        return 3;

    auto volume = mvx::makeCtPhantom(16, 2.0);
    if (!volume)
        return 4;
    std::printf("MVX %d.%d.%d package consumer ok\n", mvx::runtimeVersion().major, mvx::runtimeVersion().minor,
                mvx::runtimeVersion().patch);
    return 0;
}
