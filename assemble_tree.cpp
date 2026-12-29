#include <atomic>
#include <boost/asio.hpp>
#include <boost/filesystem.hpp>
#include <boost/process.hpp>
#include <boost/process/pipe.hpp>
#include <boost/program_options.hpp>
#include <boost/program_options/detail/parsers.hpp>
#include <boost/program_options/errors.hpp>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/value_semantic.hpp>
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

constexpr bool DefaultIsDisAsmMode = false;

fs::path LlvmAsPath = "llvm-as";
fs::path LlvmDisPath = "llvm-dis";
bool IsDisAsmMode = DefaultIsDisAsmMode;
string SourceRoot;
boost::filesystem::path CurrentDir = boost::filesystem::current_path();

atomic<bool> hasFatalError(false);
atomic<unsigned> llvmAsErrorNum(0);

static const fs::path &getActiveTool() {
  return IsDisAsmMode ? LlvmDisPath : LlvmAsPath;
}

constexpr string TEXT_FILE_EXTENSION = ".ll";
constexpr string BINARY_FILE_EXTENSION = ".bc";

static const string &getSourceFileExtension() {
  return IsDisAsmMode ? BINARY_FILE_EXTENSION : TEXT_FILE_EXTENSION;
}

static const string &getOutputFileExtension() {
  return IsDisAsmMode ? TEXT_FILE_EXTENSION : BINARY_FILE_EXTENSION;
}

template<typename ostream>
static void dumpStreamToStream(ostream &syncedOut, boost::process::ipstream &out) {
  if (out.peek() != istream::traits_type::eof())
    syncedOut << out.rdbuf();
}

static string asmDisasmSourceFile(const fs::path &RelativeSourcePath) {
  if (hasFatalError.load())
    return "";

  stringstream syncedErr;
  syncedErr << "Processing " << RelativeSourcePath.string() << "\n";

  fs::path SourcePath = SourceRoot / RelativeSourcePath;
  fs::path OutputPath = (CurrentDir / RelativeSourcePath).replace_extension(getOutputFileExtension());

  boost::system::error_code ec;
  fs::create_directories(OutputPath.parent_path(), ec);
  if (ec) {
    hasFatalError.store(true);
    syncedErr << "error: cannot create directory " << OutputPath.parent_path() << "\n";
    return syncedErr.str();
  }

  boost::process::ipstream llvmAsErrStream;
  int llvmAsExitCode = 0;
  try {
    llvmAsExitCode = boost::process::system(getActiveTool(),
        SourcePath, "-o", OutputPath, (boost::process::std_out & boost::process::std_err) > llvmAsErrStream);
  } catch (const exception &e) {
    hasFatalError.store(true);
    syncedErr << "error: " << getActiveTool() << " launch failed: " << e.what() << "\n";
    return syncedErr.str();
  }

  if (llvmAsExitCode) {
    ++llvmAsErrorNum;
    syncedErr << "error: " << getActiveTool() << " failed: " << "\n";
  }

  dumpStreamToStream(syncedErr, llvmAsErrStream);
  syncedErr << "exitCode " << llvmAsExitCode << "\n";

  return syncedErr.str();
}

int main(int Argc, char *Argv[]) {
  unsigned DefaultThreads = thread::hardware_concurrency();
  if (!DefaultThreads)
    DefaultThreads = 1;
  unsigned NumThreads = DefaultThreads;

  string ToolsPath = "";

  po::options_description OptionsDesc("Available options");
  OptionsDesc.add_options()
    ("help,h", "Show this message.")
    ("disasm", po::bool_switch(&IsDisAsmMode)->default_value(DefaultIsDisAsmMode), "Disassemble .bc files.")
    ("tools", po::value<string>(&ToolsPath)->default_value(""), "Path to LLVM binaries.")
    ("source", po::value<string>(&SourceRoot)->required(), "Path to sources.")
    ("threads,j",
       po::value<unsigned>(&NumThreads)->default_value(DefaultThreads),
       "Number of threads. Defaults to the number of CPU threads.");

  po::variables_map VMap;
  try {
    po::store(po::parse_command_line(Argc, Argv, OptionsDesc), VMap);
    po::notify(VMap);
  } catch (const po::error &e) {
    cerr << "Argument error: " << e.what() << "\n" << OptionsDesc << "\n";
    return 1;
  }

  if (VMap.contains("help")) {
    cout << OptionsDesc << "\n";
    return 0;
  }

  if (!NumThreads) {
    cerr << "error: number of threads must be at least 1\n";
    return 1;
  }

  if (!ToolsPath.empty()) {
    LlvmAsPath = ToolsPath / LlvmAsPath;
    LlvmDisPath = ToolsPath / LlvmDisPath;

    if (!fs::exists(getActiveTool())) {
      cerr << "error: " << getActiveTool() << " not found\n";
      return 1;
    }
  }

  cout << "Using tool " << getActiveTool() << "\n";

  if (!fs::exists(SourceRoot) || !fs::is_directory(SourceRoot)) {
    cerr << "error: source code path does not exist!\n";
    return 1;
  }

  vector<fs::path> SourceFiles;
  for (const auto &entry : fs::recursive_directory_iterator(SourceRoot)) {
    if (fs::is_regular_file(entry.status()) && entry.path().extension() == getSourceFileExtension())
      SourceFiles.push_back(entry.path().lexically_relative(SourceRoot));
  }

  sort(SourceFiles.begin(), SourceFiles.end());

  vector<optional<string>> results(SourceFiles.size());
  unsigned nextToPrint = 0;

  asio::thread_pool pool(NumThreads);
  mutex outputMtx;
  for (unsigned i = 0; i < SourceFiles.size(); ++i) {
    if (hasFatalError.load())
      break;

    asio::post(pool, [&SourceFiles, &results, &outputMtx, &nextToPrint, i]() {
        string result = asmDisasmSourceFile(SourceFiles[i]);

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

  cout << "Total " << getSourceFileExtension() << " files: " << SourceFiles.size() << "\n";
  cout << "Total " << getActiveTool() << " errors: " << llvmAsErrorNum.load() << "\n";

  return hasFatalError.load();
}
