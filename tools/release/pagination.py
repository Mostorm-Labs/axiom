"""Collect complete GitHub lists and reject inconsistent or repeated pages."""


def collect(api, path, field=None):
    items, total = [], None
    for page in range(1, 101):
        response = api(path if page == 1 else path + '&page=' + str(page))
        if field:
            entries, count = response[field], response['total_count']
            if type(count) is not int or count < 0 or (total is not None and total != count):
                raise ValueError('Inconsistent GitHub listing')
            total = count
        else:
            entries = response
        if not isinstance(entries, list) or len(entries) > 100:
            raise ValueError('Malformed GitHub listing')
        items.extend(entries)
        if total is not None and len(items) > total:
            raise ValueError('Incomplete GitHub listing')
        if len(entries) < 100:
            if total is not None and len(items) != total:
                raise ValueError('Incomplete GitHub listing')
            if len(items) >= 100:
                ids = [item['id'] for item in items]
                if any(type(key) is not int or key < 1 for key in ids) or len(ids) != len(set(ids)):
                    raise ValueError('Ambiguous GitHub listing')
            return items
    raise ValueError('GitHub listing exceeds safety limit')
