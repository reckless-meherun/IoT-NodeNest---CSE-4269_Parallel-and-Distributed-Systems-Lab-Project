cmake_minimum_required(VERSION 3.16)
project(pds_dht LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
find_package(OpenMP)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Controller stays plain C++ for now
add_executable(dht_controller src/controller/main.cpp)

# --- gRPC + Protobuf for node ---
find_package(PkgConfig REQUIRED)
pkg_check_modules(GRPC REQUIRED grpc++ grpc)
pkg_check_modules(PROTOBUF REQUIRED protobuf)

find_program(PROTOC_EXECUTABLE protoc REQUIRED)
find_program(GRPC_CPP_PLUGIN grpc_cpp_plugin REQUIRED)

set(PROTO_FILE ${CMAKE_CURRENT_SOURCE_DIR}/proto/dht.proto)
set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${GEN_DIR})

set(PROTO_SRCS
  ${GEN_DIR}/dht.pb.cc
  ${GEN_DIR}/dht.grpc.pb.cc
)
set(PROTO_HDRS
  ${GEN_DIR}/dht.pb.h
  ${GEN_DIR}/dht.grpc.pb.h
)

add_custom_command(
  OUTPUT ${PROTO_SRCS} ${PROTO_HDRS}
  COMMAND ${PROTOC_EXECUTABLE}
  ARGS
    "--proto_path=${CMAKE_CURRENT_SOURCE_DIR}/proto"
    "--cpp_out=${GEN_DIR}"
    "--grpc_out=${GEN_DIR}"
    "--plugin=protoc-gen-grpc=${GRPC_CPP_PLUGIN}"
    "${PROTO_FILE}"
  DEPENDS ${PROTO_FILE}
  COMMENT "Generating gRPC and protobuf sources from dht.proto"
  VERBATIM
)


add_library(dht_proto STATIC ${PROTO_SRCS})
target_include_directories(dht_proto PUBLIC ${GEN_DIR})
target_include_directories(dht_proto PUBLIC ${GRPC_INCLUDE_DIRS} ${PROTOBUF_INCLUDE_DIRS})
target_link_directories(dht_proto PUBLIC ${GRPC_LIBRARY_DIRS} ${PROTOBUF_LIBRARY_DIRS})
target_link_libraries(dht_proto PUBLIC ${GRPC_LIBRARIES} ${PROTOBUF_LIBRARIES})

add_executable(dht_node
  src/node/main.cpp
  src/node/chord.cpp
)
if(OpenMP_CXX_FOUND)
  target_link_libraries(dht_node PRIVATE OpenMP::OpenMP_CXX)
endif()
target_link_libraries(dht_node PRIVATE dht_proto)
target_include_directories(dht_node PRIVATE ${GEN_DIR})

add_executable(dht_client src/client/main.cpp)
target_link_libraries(dht_client PRIVATE dht_proto)
target_include_directories(dht_client PRIVATE ${GEN_DIR})

# --- MPI simulator (each rank = one Chord node) ---
find_package(MPI REQUIRED)

add_executable(dht_mpi
  src/mpi/main.cpp
  src/node/chord.cpp
)

target_include_directories(dht_mpi PRIVATE src/node)
target_link_libraries(dht_mpi PRIVATE MPI::MPI_CXX)