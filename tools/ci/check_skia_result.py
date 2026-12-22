import os


def check(mode, classifier, producer, consumer):
    if classifier != 'success' or mode not in ('none', 'consumer', 'platform', 'full'):
        return False
    return (producer == ('success' if mode in ('platform', 'full') else 'skipped') and
            consumer == ('success' if mode == 'consumer' else 'skipped'))


if __name__ == '__main__':
    if not check(os.environ['MODE'], os.environ['CLASSIFY'], os.environ['PRODUCER'], os.environ['CONSUMER']):
        raise SystemExit('Skia classifier or selected workflow did not succeed')
