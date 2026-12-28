#include <atomic>
#include <boost/asio.hpp>
#include <boost/filesystem.hpp>
#include <boost/process.hpp>
#include <boost/process/pipe.hpp>
#include <boost/program_options.hpp>
#include <boost/program_options/detail/parsers.hpp>
#include <boost/program_options/errors.hpp>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>
#include <boost/system/detail/error_code.hpp>
#include <exception>
#include <iostream>
#include <istream>
#include <mutex>
#include <vector>

namespace asio = boost::asio;
namespace fs = boost::filesystem;
namespace po = boost::program_options;
using namespace std;

const fs::path LLVM_AS_PATH = "/home/vlad/llvm/build/native/bin/llvm-as";
const fs::path SOURCE_ROOT = "/home/vlad/llvm/llvm-project";
boost::filesystem::path currentDir = boost::filesystem::current_path();

atomic<bool> hasFatalError(false);
atomic<unsigned> llvmAsErrorNum(0);

template<typename ostream>
static void dumpStreamToStream(ostream &syncedOut, boost::process::ipstream &out) {
  if (out.peek() != istream::traits_type::eof())
    syncedOut << out.rdbuf();
}

static string assembleLL(const fs::path &relativeLLPath) {
  if (hasFatalError.load())
    return "";

  stringstream syncedErr;
  syncedErr << "Processing " << relativeLLPath.string() << "\n";

  fs::path LLPath = SOURCE_ROOT / relativeLLPath;
  fs::path BCPath = (currentDir / relativeLLPath).replace_extension(".bc");

  boost::system::error_code ec;
  fs::create_directories(BCPath.parent_path(), ec); 
  if (ec) {
    hasFatalError.store(true);
    syncedErr << "error: cannot create directory " << BCPath.parent_path() << "\n";
    return syncedErr.str();
  }

  boost::process::ipstream llvmAsErrStream;
  int llvmAsExitCode = 0;
  try {
    llvmAsExitCode = boost::process::system(LLVM_AS_PATH,
        LLPath, "-o", BCPath, (boost::process::std_out & boost::process::std_err) > llvmAsErrStream);
  } catch (const exception &e) {
    hasFatalError.store(true);
    syncedErr << "error: llvm-as launch failed: " << e.what() << "\n";
    return syncedErr.str();
  }

  if (llvmAsExitCode) {
    ++llvmAsErrorNum;
    syncedErr << "error: llvm-as failed: " << "\n";
  }

  dumpStreamToStream(syncedErr, llvmAsErrStream);
  syncedErr << "exitCode " << llvmAsExitCode << "\n";

  return syncedErr.str();
}

int main(int argc, char *argv[]) {
  unsigned defaultThreads = thread::hardware_concurrency();
  if (!defaultThreads)
    defaultThreads = 1;
  unsigned numThreads = defaultThreads;

  po::options_description optionsDesc("Available options");
  optionsDesc.add_options()
    ("help,h", "Show this message.")
    ("threads,j",
       po::value<unsigned>(&numThreads)->default_value(defaultThreads),
       "Number of threads. Defaults to the number of CPU threads.");

  po::variables_map vmap;
  try {
    po::store(po::parse_command_line(argc, argv, optionsDesc), vmap);
    po::notify(vmap);
  } catch (const po::error &e) {
    cerr << "Argument error: " << e.what() << "\n" << optionsDesc << "\n";
    return 1;
  }

  if (vmap.contains("help")) {
    cout << optionsDesc << "\n";
    return 0;
  }

  if (!numThreads) {
    cerr << "error: number of threads must be at least 1\n";
    return 1;
  }

  if (!fs::exists(SOURCE_ROOT) || !fs::is_directory(SOURCE_ROOT)) {
    cerr << "error: source code path does not exist!\n";
    return 1;
  }

  vector<fs::path> LLFiles;
  for (const auto &entry : fs::recursive_directory_iterator(SOURCE_ROOT)) {
    if (fs::is_regular_file(entry.status()) && entry.path().extension() == ".ll")
      LLFiles.push_back(entry.path().lexically_relative(SOURCE_ROOT));
  }

  sort(LLFiles.begin(), LLFiles.end());

  vector<optional<string>> results(LLFiles.size());
  unsigned nextToPrint = 0;

  asio::thread_pool pool(numThreads);
  mutex outputMtx;
  for (unsigned i = 0; i < LLFiles.size(); ++i) {
    if (hasFatalError.load())
      break;

    asio::post(pool, [&LLFiles, &results, &outputMtx, &nextToPrint, i]() {
        string result = assembleLL(LLFiles[i]);

        std::lock_guard<mutex> lock(outputMtx);
        results[i] = std::move(result);

        while (nextToPrint < results.size() && results[nextToPrint]) {
          cerr << *results[nextToPrint] << flush;
          results[nextToPrint].reset();
          ++nextToPrint;
        }
      });
  }
  pool.join();

  cout << "Total .ll files: " << LLFiles.size() << "\n";
  cout << "Total llvm-as errors: " << llvmAsErrorNum.load() << "\n";

  return hasFatalError.load();
}
