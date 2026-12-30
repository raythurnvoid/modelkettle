#include "child.h"
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <cstdio>

namespace {
std::wstring wide(const std::string& text) {
  std::wstring out(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
  return out;
}
// The quoting rule of CommandLineToArgvW: a backslash counts only before a quote.
void append(std::wstring& line, const std::wstring& arg) {
  if (!line.empty()) line += L' ';
  line += L'"';
  std::size_t slashes = 0;
  for (const auto c : arg) {
    if (c == L'"') line.append(slashes + 1, L'\\');
    slashes = c == L'\\' ? slashes + 1 : 0;
    line += c;
  }
  line.append(slashes, L'\\');
  line += L'"';
}
}

struct Process::State {
  HANDLE process = nullptr, job = nullptr, in = nullptr, out = nullptr;
  ~State() {
    for (const auto handle : {process, job, in, out})
      if (handle) CloseHandle(handle);
  }
};

Process::Process(const std::vector<std::string>& args, bool all) : state_(std::make_unique<State>()) {
  const auto check = [](bool ok) {
    if (!ok) throw std::runtime_error("The worker did not start (Windows error " + std::to_string(GetLastError()) + ").");
  };
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  HANDLE in = nullptr, out = nullptr;
  check(CreatePipe(&in, &state_->in, &inherit, 1 << 21));
  const std::unique_ptr<void, decltype(&CloseHandle)> close_in(in, CloseHandle);
  check(CreatePipe(&state_->out, &out, &inherit, 0));
  const std::unique_ptr<void, decltype(&CloseHandle)> close_out(out, CloseHandle);
  check(SetHandleInformation(state_->in, HANDLE_FLAG_INHERIT, 0) && SetHandleInformation(state_->out, HANDLE_FLAG_INHERIT, 0));
  // The system ends the child when this job closes, also after a crash here.
  state_->job = CreateJobObjectW(nullptr, nullptr);
  check(state_->job != nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  check(SetInformationJobObject(state_->job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)));

  // The child gets only these handles.
  HANDLE handles[] = {in, out, all ? nullptr : GetStdHandle(STD_ERROR_HANDLE)};
  const bool errors = handles[2] && handles[2] != INVALID_HANDLE_VALUE &&
      SetHandleInformation(handles[2], HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
  std::vector<char> buffer(size);
  const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
  check(InitializeProcThreadAttributeList(list, 2, 0, &size));
  const std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, decltype(&DeleteProcThreadAttributeList)> free_list(list, DeleteProcThreadAttributeList);
  check(UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, (errors ? 3 : 2) * sizeof(HANDLE), nullptr, nullptr));
  check(UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &state_->job, sizeof(HANDLE), nullptr, nullptr));
  STARTUPINFOEXW start{};
  start.StartupInfo.cb = sizeof(start);
  start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  start.StartupInfo.hStdInput = in;
  start.StartupInfo.hStdOutput = out;
  start.StartupInfo.hStdError = all ? out : errors ? handles[2] : nullptr;
  start.lpAttributeList = list;
  std::wstring line;
  for (const auto& arg : args) append(line, wide(arg));
  PROCESS_INFORMATION info{};
  check(CreateProcessW(wide(args.front()).c_str(), line.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &start.StartupInfo, &info));
  state_->process = info.hProcess;
  CloseHandle(info.hThread);
}

bool Process::write(const void* data, std::size_t size) {
  for (auto at = static_cast<const char*>(data); size;) {
    DWORD done = 0;
    if (!WriteFile(state_->in, at, static_cast<DWORD>(size), &done, nullptr)) return false;
    at += done;
    size -= done;
  }
  return true;
}

std::size_t Process::read(void* data, std::size_t size) {
  DWORD done = 0;
  return ReadFile(state_->out, data, static_cast<DWORD>(size), &done, nullptr) ? done : 0;
}

void Process::kill() { TerminateJobObject(state_->job, 1); }

Process::~Process() {
  kill();
  WaitForSingleObject(state_->process, 5'000);
  // Its children need a moment more, and a model must have left the memory when this returns.
  JOBOBJECT_BASIC_ACCOUNTING_INFORMATION all{};
  for (int i = 0; i < 500 && QueryInformationJobObject(state_->job, JobObjectBasicAccountingInformation, &all, sizeof(all), nullptr) && all.ActiveProcesses; ++i) Sleep(10);
}

void binary_pipes() {
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
}

#else
#include <cerrno>
#include <csignal>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

struct Process::State {
  pid_t process = -1;
  int in = -1, out = -1;
};

Process::Process(const std::vector<std::string>& args, bool errors) : state_(std::make_unique<State>()) {
  // A write to a child that is gone returns an error. It must not end this program.
  std::signal(SIGPIPE, SIG_IGN);
  int in[2], out[2];
  if (pipe(in) != 0) throw std::runtime_error("The worker pipe did not open.");
  if (pipe(out) != 0) {
    close(in[0]), close(in[1]);
    throw std::runtime_error("The worker pipe did not open.");
  }
  std::vector<char*> list;
  for (const auto& arg : args) list.push_back(const_cast<char*>(arg.c_str()));
  list.push_back(nullptr);
  const auto process = fork();
  if (process == 0) {
#ifdef __linux__
    prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
    // The children of the child get the same group, so kill() ends them too.
    setpgid(0, 0);
    dup2(in[0], 0), dup2(out[1], 1);
    if (errors) dup2(out[1], 2);
    for (const auto pipe : {in[0], in[1], out[0], out[1]}) close(pipe);
    execv(list[0], list.data());
    _exit(127);
  }
  close(in[0]), close(out[1]);
  if (process < 0) {
    close(in[1]), close(out[0]);
    throw std::runtime_error("The worker did not start.");
  }
  *state_ = {process, in[1], out[0]};
}

bool Process::write(const void* data, std::size_t size) {
  for (auto at = static_cast<const char*>(data); size;) {
    const auto done = ::write(state_->in, at, size);
    if (done < 0 && errno == EINTR) continue;
    if (done <= 0) return false;
    at += done;
    size -= static_cast<std::size_t>(done);
  }
  return true;
}

std::size_t Process::read(void* data, std::size_t size) {
  for (;;) {
    const auto done = ::read(state_->out, data, size);
    if (done < 0 && errno == EINTR) continue;
    return done > 0 ? static_cast<std::size_t>(done) : 0;
  }
}

void Process::kill() {
  ::kill(-state_->process, SIGKILL);
  ::kill(state_->process, SIGKILL);
}

Process::~Process() {
  kill();
  waitpid(state_->process, nullptr, 0);
  close(state_->in), close(state_->out);
}

void binary_pipes() {}
#endif
