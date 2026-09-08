import functools
import logging
import time
from collections.abc import Callable
from copy import deepcopy
from typing import Protocol, TypeAlias, TypeVar

logger: logging.Logger = logging.getLogger("vrlib.topotest")

Json: TypeAlias = None | bool | int | float | str | list["Json"] | dict[str, "Json"]

DiffAcc: TypeAlias = tuple[int, str]

_T = TypeVar("_T")


class VtyshRunner(Protocol):
    def vtysh_cmd(self, command: str, isjson: bool = False) -> Json: ...


class json_cmp_result(object):
    # json_cmp result class for better assertion messages.

    def __init__(self) -> None:
        self.errors: list[str] = []

    def add_error(self, error: str) -> None:
        # Appends an error message (split into lines) to the result.
        for line in error.splitlines():
            self.errors.append(line)

    def has_errors(self) -> bool:
        # True if there were errors, otherwise False.
        return len(self.errors) > 0

    def gen_report(self) -> list[str]:
        headline = ["Generated JSON diff error report:", ""]
        return headline + self.errors

    def __str__(self) -> str:
        return (
            "Generated JSON diff error report:\n\n\n" + "\n".join(self.errors) + "\n\n"
        )


def gen_json_diff_report(
    output: Json, expected: Json, exact: bool = False, path: str = "> $", acc: DiffAcc = (0, "")
) -> DiffAcc:
    # Recursive JSON compare workhorse; accumulates a human-readable error
    # report as (error_count, message) through `acc`.

    def dump_json(v: Json) -> str:
        if isinstance(v, (dict, list)):
            import json

            return "\t" + "\t".join(
                json.dumps(v, indent=4, separators=(",", ": ")).splitlines(True)
            )
        else:
            return "'{}'".format(v)

    def json_type(v: Json) -> str:
        if isinstance(v, list):
            return "Array"
        elif isinstance(v, dict):
            return "Object"
        elif isinstance(v, bool):
            return "Boolean"
        elif isinstance(v, (int, float)):
            return "Number"
        elif isinstance(v, str):
            return "String"
        else:
            return "null"

    def get_errors(other_acc: DiffAcc) -> str:
        return other_acc[1]

    def get_errors_n(other_acc: DiffAcc) -> int:
        return other_acc[0]

    def add_error(acc: DiffAcc, msg: str, points: int = 1) -> DiffAcc:
        return (acc[0] + points, acc[1] + "{}: {}\n".format(path, msg))

    def merge_errors(acc: DiffAcc, other_acc: DiffAcc) -> DiffAcc:
        return (acc[0] + other_acc[0], acc[1] + other_acc[1])

    def add_idx(idx: int) -> str:
        return "{}[{}]".format(path, idx)

    def add_key(key: str) -> str:
        return "{}->{}".format(path, key)

    def has_errors(other_acc: DiffAcc) -> bool:
        return other_acc[0] > 0

    if expected == "*" or (
        not isinstance(output, (list, dict))
        and not isinstance(expected, (list, dict))
        and output == expected
    ):
        return acc
    elif (
        not isinstance(output, (list, dict))
        and not isinstance(expected, (list, dict))
        and output != expected
    ):
        acc = add_error(
            acc,
            "output has element with value '{}' but in expected it has value '{}'".format(
                output, expected
            ),
        )
    elif (
        isinstance(output, list)
        and isinstance(expected, list)
        and ((len(expected) > 0 and expected[0] == "__ordered__") or exact)
    ):
        if not exact:
            del expected[0]
        if len(output) != len(expected):
            acc = add_error(
                acc,
                "output has Array of length {} but in expected it is of length {}".format(
                    len(output), len(expected)
                ),
            )
        else:
            for idx, v1, v2 in zip(range(0, len(output)), output, expected):
                acc = merge_errors(
                    acc, gen_json_diff_report(v1, v2, exact=exact, path=add_idx(idx))
                )
    elif isinstance(output, list) and isinstance(expected, list):
        if len(output) < len(expected):
            acc = add_error(
                acc,
                "output has Array of length {} but in expected it is of length {}".format(
                    len(output), len(expected)
                ),
            )
        else:
            for idx2, v2 in zip(range(0, len(expected)), expected):
                found_match = False
                closest_diff: DiffAcc | None = None
                closest_idx: int | None = None
                for idx1, v1 in zip(range(0, len(output)), output):
                    tmp_v1 = deepcopy(v1)
                    tmp_v2 = deepcopy(v2)
                    tmp_diff = gen_json_diff_report(tmp_v1, tmp_v2, path=add_idx(idx1))
                    if not has_errors(tmp_diff):
                        found_match = True
                        del output[idx1]
                        break
                    elif not closest_diff or get_errors_n(tmp_diff) < get_errors_n(
                        closest_diff
                    ):
                        closest_diff = tmp_diff
                        closest_idx = idx1
                if not found_match and isinstance(v2, (list, dict)):
                    assert closest_diff is not None
                    sub_error = "\n\n\t{}".format(
                        "\t".join(get_errors(closest_diff).splitlines(True))
                    )
                    acc = add_error(
                        acc,
                        (
                            "expected has the following element at index {} which is not present in output: "
                            + "\n\n{}\n\n\tClosest match in output is at index {} with the following errors: {}"
                        ).format(idx2, dump_json(v2), closest_idx, sub_error),
                    )
                if not found_match and not isinstance(v2, (list, dict)):
                    acc = add_error(
                        acc,
                        "expected has the following element at index {} which is not present in output: {}".format(
                            idx2, dump_json(v2)
                        ),
                    )
    elif isinstance(output, dict) and isinstance(expected, dict) and exact:
        invalid_keys_d1 = [k for k in output.keys() if k not in expected.keys()]
        invalid_keys_d2 = [k for k in expected.keys() if k not in output.keys()]
        for k in invalid_keys_d1:
            acc = add_error(
                acc, "output has key '{}' which is not present in expected".format(k)
            )
        for k in invalid_keys_d2:
            acc = add_error(
                acc, "expected has key '{}' which is not present in output".format(k)
            )
        valid_keys_intersection = [k for k in output.keys() if k in expected.keys()]
        for k in valid_keys_intersection:
            acc = merge_errors(
                acc,
                gen_json_diff_report(
                    output[k], expected[k], exact=exact, path=add_key(k)
                ),
            )
    elif isinstance(output, dict) and isinstance(expected, dict):
        none_keys = [k for k, v in expected.items() if v is None]
        none_keys_present = [k for k in output.keys() if k in none_keys]
        for k in none_keys_present:
            acc = add_error(
                acc, "output has key '{}' which is not supposed to be present".format(k)
            )
        keys = [k for k, v in expected.items() if v is not None]
        invalid_keys_intersection = [k for k in keys if k not in output.keys()]
        for k in invalid_keys_intersection:
            acc = add_error(
                acc, "expected has key '{}' which is not present in output".format(k)
            )
        valid_keys_intersection = [k for k in keys if k in output.keys()]
        for k in valid_keys_intersection:
            acc = merge_errors(
                acc,
                gen_json_diff_report(
                    output[k], expected[k], exact=exact, path=add_key(k)
                ),
            )
    else:
        acc = add_error(
            acc,
            "output has element of type '{}' but the corresponding element in expected is of type '{}'".format(
                json_type(output), json_type(expected)
            ),
            points=2,
        )

    return acc


def json_cmp(output: Json, expected: Json, exact: bool = False) -> json_cmp_result | None:
    (errors_n, errors) = gen_json_diff_report(
        deepcopy(output), deepcopy(expected), exact=exact
    )

    if errors_n > 0:
        result = json_cmp_result()
        result.add_error(errors)
        return result
    else:
        return None


def router_output_cmp(router: VtyshRunner, cmd: str, expected: str) -> str | None:
    # Runs `cmd` in router, compares raw text output with `expected`.
    # isjson defaults False, so every real vtysh_cmd() returns str here.
    output = router.vtysh_cmd(cmd)
    assert isinstance(output, str)
    return None if output.strip() == expected.strip() else output


def router_json_cmp(
    router: VtyshRunner, cmd: str, data: Json, exact: bool = False
) -> json_cmp_result | None:
    # Runs `cmd` (normally ending in 'json') and compares with `data`.
    return json_cmp(router.vtysh_cmd(cmd, isjson=True), data, exact)


def run_and_expect(
    func: "functools.partial[_T] | Callable[[], _T]", what: _T, count: int = 20, wait: float = 3
) -> tuple[bool, _T | None]:
    # Polls func() up to `count` times, `wait` seconds apart, until the
    # result equals `what`. Returns (True, result) on success, else
    # (False, last result). Defaults: 20 tries x 3s.
    start_time = time.time()
    if isinstance(func, functools.partial):
        func_name = func.func.__name__
    else:
        func_name = func.__name__

    minimum_count = 20
    minimum_wait = 3
    minimum_wait_time = 15
    wait_time = wait * count
    if wait_time < minimum_wait_time:
        logger.warning(
            "Waiting time is too small (count=%s, wait=%s), using default values (count=%s, wait=%s)",
            count,
            wait,
            minimum_count,
            minimum_wait,
        )
        count = minimum_count
        wait = minimum_wait

    logger.debug(
        "'%s' polling started (interval %s secs, maximum %s tries)",
        func_name,
        wait,
        count,
    )

    result: _T | None = None
    while count > 0:
        result = func()
        if result != what:
            time.sleep(wait)
            count -= 1
            continue

        end_time = time.time()
        logger.debug(
            "'%s' succeeded after %.2f seconds", func_name, end_time - start_time
        )
        return (True, result)

    end_time = time.time()
    logger.error("'%s' failed after %.2f seconds", func_name, end_time - start_time)
    return (False, result)


def run_and_expect_type(
    func: "functools.partial[_T] | Callable[[], _T]",
    etype: type[_T],
    count: int = 20,
    wait: float = 3,
    avalue: _T | None = None,
) -> tuple[bool, _T | None]:
    start_time = time.time()
    if isinstance(func, functools.partial):
        func_name = func.func.__name__
    else:
        func_name = func.__name__

    wait_time = wait * count
    assert wait_time >= 5, (
        "Waiting time is too small (count={}, wait={}), adjust timer values".format(
            count, wait
        )
    )

    logger.debug(
        "'%s' polling started (interval %s secs, maximum wait %s secs)",
        func_name,
        wait,
        int(wait * count),
    )

    result: _T | None = None
    while count > 0:
        result = func()
        if not isinstance(result, etype):
            logger.debug(
                "Expected result type '%s' got '%s' instead", etype, type(result)
            )
            time.sleep(wait)
            count -= 1
            continue

        if etype != type(None) and avalue is not None and result != avalue:
            logger.debug("Expected value '%s' got '%s' instead", avalue, result)
            time.sleep(wait)
            count -= 1
            continue

        end_time = time.time()
        logger.debug(
            "'%s' succeeded after %.2f seconds", func_name, end_time - start_time
        )
        return (True, result)

    end_time = time.time()
    logger.error("'%s' failed after %.2f seconds", func_name, end_time - start_time)
    return (False, result)
