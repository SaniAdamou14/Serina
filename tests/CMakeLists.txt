# Framework de test réel (Catch2 v3). Cherche une installation système
# d'abord, télécharge sinon : même approche que nlohmann/json dans
# src/CMakeLists.txt.
find_package(Catch2 3 QUIET)
if(NOT Catch2_FOUND)
    message(STATUS "Catch2 not found, downloading...")
    include(FetchContent)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.7.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
endif()

include(Catch)

# WorldSimulation.hpp and everything it composes (Region, PopulationManager,
# EcosystemTaxonomy, EcologicalInteractions, EvolutionaryConstraints,
# EnvironmentalAdaptation) are header-only, so this target needs no library
# beyond Catch2 itself -- except nlohmann_json (header-only too, only the
# lightweight <nlohmann/json_fwd.hpp> forward declaration is actually
# needed here) since WorldSimulation.hpp declares
# UnifiedWorldSimulator::toJson()/fromJson() (defined in
# SimulationSerialization.hpp, see test_simulation_serialization below).
add_executable(test_world_simulation test_world_simulation.cpp)
target_link_libraries(test_world_simulation PRIVATE Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
target_include_directories(test_world_simulation PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_world_simulation PRIVATE cxx_std_20)
catch_discover_tests(test_world_simulation)

# Serina/DaemonProtocol.hpp (registry + command dispatch) plus the real
# sockets in Serina/NetSocket.hpp for the one end-to-end wire-format test.
find_package(Threads REQUIRED)
add_executable(test_daemon_protocol test_daemon_protocol.cpp)
target_link_libraries(test_daemon_protocol PRIVATE
    Catch2::Catch2WithMain
    nlohmann_json::nlohmann_json
    Threads::Threads
)
target_include_directories(test_daemon_protocol PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_daemon_protocol PRIVATE cxx_std_20)
if(WIN32)
    target_link_libraries(test_daemon_protocol PRIVATE ws2_32)
endif()
catch_discover_tests(test_daemon_protocol)

# Serina/SimulationSerialization.hpp (sauvegarde/reprise, Chantier H) : a
# besoin de la vraie bibliothèque nlohmann/json (pas seulement la
# déclaration avancée que WorldSimulation.hpp utilise), donc une cible
# séparée de test_world_simulation plutôt que d'imposer cette dépendance à
# tout le fichier existant.
# Serina/TraitEcology.hpp (classification écologique par traits réels,
# Chantier F) : entièrement header-only, pas de dépendance nlohmann_json --
# uniquement des fonctions pures sur des doubles/entiers simples.
add_executable(test_trait_ecology test_trait_ecology.cpp)
target_link_libraries(test_trait_ecology PRIVATE Catch2::Catch2WithMain)
target_include_directories(test_trait_ecology PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_trait_ecology PRIVATE cxx_std_20)
catch_discover_tests(test_trait_ecology)

# Serina/EvolutionaryConvergence.hpp (detection de convergence evolutive,
# Chantier G2) : header-only, sans dependance nlohmann_json.
add_executable(test_evolutionary_convergence test_evolutionary_convergence.cpp)
target_link_libraries(test_evolutionary_convergence PRIVATE Catch2::Catch2WithMain)
target_include_directories(test_evolutionary_convergence PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_evolutionary_convergence PRIVATE cxx_std_20)
catch_discover_tests(test_evolutionary_convergence)

# Serina/NEAT.hpp seul, dans un binaire dedie : il remplace l'allocateur
# global pour ecraser la memoire liberee (detection des use-after-free),
# ce qu'on n'impose pas aux autres binaires de test.
add_executable(test_neat test_neat.cpp)
target_link_libraries(test_neat PRIVATE Catch2::Catch2WithMain)
target_include_directories(test_neat PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_neat PRIVATE cxx_std_20)
catch_discover_tests(test_neat)

add_executable(test_simulation_serialization test_simulation_serialization.cpp)
target_link_libraries(test_simulation_serialization PRIVATE
    Catch2::Catch2WithMain
    nlohmann_json::nlohmann_json
)
target_include_directories(test_simulation_serialization PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_simulation_serialization PRIVATE cxx_std_20)
catch_discover_tests(test_simulation_serialization)

# Graine identique = monde identique sur tous les compilateurs.
add_executable(test_determinism test_determinism.cpp)
target_link_libraries(test_determinism PRIVATE Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
target_include_directories(test_determinism PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_determinism PRIVATE cxx_std_20)
catch_discover_tests(test_determinism)

# La planète découpée en tuiles (docs/PLANET_DESIGN.md, étape 1).
add_executable(test_planet test_planet.cpp)
target_link_libraries(test_planet PRIVATE Catch2::Catch2WithMain)
target_include_directories(test_planet PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_planet PRIVATE cxx_std_20)
catch_discover_tests(test_planet)

# La vie sur la planète entière, en métapopulation (étape 4).
add_executable(test_metapopulation test_metapopulation.cpp)
target_link_libraries(test_metapopulation PRIVATE
    Catch2::Catch2WithMain
    nlohmann_json::nlohmann_json
    Threads::Threads
)
target_include_directories(test_metapopulation PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_features(test_metapopulation PRIVATE cxx_std_20)
catch_discover_tests(test_metapopulation)
